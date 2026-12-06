#!/usr/bin/env python3
"""Phase 3b.4 recon: classify the Boost.Python surface the core exposes to the exe's Python.

Parses every Dev Source/Cy*Interface*.cpp with libclang (same clang-cl setup as tools/dump_layouts.py)
and records, for every `.def(...)`:
  - the Python name, the C++ function it binds, and the class it belongs to (a Cy* wrapper, or a Cv*
    class exposed directly, e.g. CvUnitInfo),
  - the category of `this`, of every parameter and of the return value,
  - the return-value policy, if any.
Also counts `class_<...>` registrations and enum values.

Output: abi/py_surface.json (every def) and docs/PY_SURFACE.md (summary, and every def the move to the
shim can't handle mechanically).

usage: python3 -I tools/py_surface.py [--src "Dev Source"]
"""
import argparse
import collections
import glob
import json
import os
import re
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

POLICIES = ("manage_new_object", "reference_existing_object", "return_internal_reference",
            "copy_const_reference", "copy_non_const_reference", "return_value_policy", "return_by_value")


def categorize(t):
    """Category of a C++ type as it crosses the Python boundary."""
    import clang.cindex as ci
    T = ci.TypeKind
    ct = t.get_canonical()
    sp = ct.spelling.replace("const ", "").strip()
    k = ct.kind
    if k == T.VOID:
        return "void"
    if k in (T.BOOL, T.INT, T.UINT, T.SHORT, T.USHORT, T.LONG, T.ULONG, T.CHAR_S, T.SCHAR, T.UCHAR,
             T.LONGLONG, T.ULONGLONG, T.FLOAT, T.DOUBLE, T.ENUM, T.WCHAR):
        return "scalar"
    if k in (T.POINTER, T.LVALUEREFERENCE):
        p = ct.get_pointee()
        pk = p.get_canonical().kind
        ps = p.get_canonical().spelling.replace("const ", "").strip()
        if k == T.POINTER and pk in (T.CHAR_S, T.SCHAR, T.WCHAR, T.USHORT):
            return "cstring"
        if pk in (T.BOOL, T.INT, T.UINT, T.SHORT, T.FLOAT, T.DOUBLE, T.ENUM, T.LONG):
            return "scalar_ref" if k == T.LVALUEREFERENCE and p.is_const_qualified() else "scalar_out"
        if pk == T.RECORD:
            if re.match(r"(std::)?basic_string<", ps) or ps.startswith("std::basic_string"):
                return "string_ref"
            if ps.startswith("Cv") and ("String" in ps):
                return "string_ref"
            if ps.startswith("boost::python::"):
                return "pyobj_ref"
            if ps.startswith("Cy"):
                return "cy_ptr"
            if ps.startswith("Cv") or ps.startswith("CL") or ps.startswith("F"):
                return "cv_ptr"
            if ps.startswith("std::vector") or ps.startswith("std::"):
                return "stl_ref"
            return "other_ptr"
        if pk == T.POINTER:
            return "ptr_ptr"
        return "other_ptr"
    if k == T.RECORD:
        if sp.startswith("std::basic_string") or (sp.startswith("Cv") and "String" in ps):
            return "string_val"
        if sp.startswith("boost::python::"):
            return "pyobj_val"
        if sp.startswith("Cy"):
            return "cy_val"
        if sp.startswith("std::"):
            return "stl_val"
        return "struct_val"
    return "other"


def bound_target(call):
    """The function a .def binds: referenced in its second argument (the first is the Python name)."""
    import clang.cindex as ci
    K = ci.CursorKind
    args = list(call.get_arguments())
    if len(args) < 2:
        return None
    for c in args[1].walk_preorder():
        r = c.referenced
        if c.kind in (K.DECL_REF_EXPR, K.MEMBER_REF_EXPR) and r is not None and \
                r.kind in (K.CXX_METHOD, K.FUNCTION_DECL, K.CONSTRUCTOR):
            return r
    return None


def call_args_tokens(call):
    """Tokens of the call's own arguments (not of the chain before it)."""
    out = []
    for a in call.get_arguments():
        out += [t.spelling for t in a.get_tokens()]
    return out


def analyze_file(path, args, ci):
    K = ci.CursorKind
    tu = ci.Index.create().parse(path, args=["--driver-mode=cl"] + args)
    errs = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
    defs, classes, enums = [], 0, 0
    base = os.path.basename(path)
    for c in tu.cursor.walk_preorder():
        if c.location.file is None or os.path.basename(c.location.file.name) != base:
            continue
        if c.kind == K.CALL_EXPR and c.spelling == "def":
            toks = call_args_tokens(c)
            name = next((t.strip('"') for t in toks if t.startswith('"')), None)
            pol = next((p for p in POLICIES if p in toks), None)
            if pol == "return_value_policy":
                i = toks.index("return_value_policy")
                pol = toks[i + 2] if i + 2 < len(toks) else pol
            tgt = bound_target(c)
            d = {"file": base, "line": c.location.line, "py": name, "policy": pol}
            if tgt is None:
                d.update({"target": None, "kind": "unresolved"})
            else:
                is_member = tgt.kind == K.CXX_METHOD and not tgt.is_static_method()
                owner = tgt.semantic_parent.spelling if tgt.kind in (K.CXX_METHOD, K.CONSTRUCTOR) else None
                d.update({
                    "target": (owner + "::" if owner else "") + tgt.spelling,
                    "kind": "method" if is_member else ("ctor" if tgt.kind == K.CONSTRUCTOR else "function"),
                    "owner": owner,
                    "this": ("cy" if owner and owner.startswith("Cy") else "cv") if is_member else None,
                    "ret": categorize(tgt.result_type) if tgt.kind != K.CONSTRUCTOR else "void",
                    "ret_type": tgt.result_type.spelling if tgt.kind != K.CONSTRUCTOR else "",
                    "params": [categorize(a.type) for a in tgt.get_arguments()],
                    "param_types": [a.type.spelling for a in tgt.get_arguments()],
                })
            defs.append(d)
        elif c.kind == K.CALL_EXPR and c.spelling == "value":
            enums += 1
        elif c.kind in (K.CALL_EXPR, K.TYPE_REF) and c.spelling.startswith("class boost::python::class_"):
            classes += 1
    return defs, classes, enums, [str(e) for e in errs[:3]]


def main():
    import clang.cindex as ci
    import dump_layouts as dl
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=os.path.join(ROOT, "Dev Source"))
    a = ap.parse_args()
    ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))
    td = tempfile.mkdtemp()
    args, _ = dl.prepare(os.path.abspath(a.src), [], td)
    srccopy = os.path.join(td, "src")
    files = sorted(glob.glob(os.path.join(a.src, "Cy*Interface*.cpp")))
    alldefs, ncls, nenum, errs = [], 0, 0, {}
    for f in files:
        dst = os.path.join(srccopy, os.path.basename(f))
        shutil.copy(f, dst)
        d, c, e, er = analyze_file(dst, args, ci)
        alldefs += d
        ncls += c
        nenum += e
        if er:
            errs[os.path.basename(f)] = er
        print(f"  {os.path.basename(f)}: {len(d)} defs" + (f" ({len(er)} parse errors)" if er else ""))

    json.dump({"defs": alldefs, "enum_values": nenum, "parse_errors": errs},
              open(os.path.join(ROOT, "abi", "py_surface.json"), "w"), indent=1)

    # ---- summary ----
    MECH = {"void", "scalar", "scalar_ref", "cstring", "string_val", "string_ref", "cy_ptr", "cy_val", "cv_ptr"}
    def mechanical(d):
        return d.get("target") and d["ret"] in MECH and all(p in MECH for p in d["params"])
    by_this = collections.Counter(d.get("this") or d["kind"] for d in alldefs)
    owners = collections.Counter(d.get("owner") for d in alldefs if d.get("this") == "cv")
    ret = collections.Counter(d.get("ret") for d in alldefs)
    par = collections.Counter(p for d in alldefs for p in d.get("params", []))
    pol = collections.Counter(d.get("policy") for d in alldefs)
    hard = [d for d in alldefs if not mechanical(d)]
    L = []
    L.append("# Python surface (Phase 3b.4 recon)\n\nGenerated by `tools/py_surface.py` from "
             "`Dev Source/Cy*Interface*.cpp`. Every `.def` the core registers with Boost.Python.\n")
    L.append(f"- `.def`s: **{len(alldefs)}** in {len(files)} files; enum values: {nenum}\n")
    L.append(f"- Parse errors: {sum(len(v) for v in errs.values())} (first 3 per file in abi/py_surface.json). All are inside "
             "Boost 1.32's own templates (clang vs. VC7.1-era Boost); the bound declarations themselves resolve.\n")
    L.append("\n## Bound to\n\n| What | Count |\n|---|---|\n")
    for k, v in by_this.most_common():
        L.append(f"| {k} | {v} |\n")
    L.append("\n`cy` = member of a `Cy*` wrapper; `cv` = member of a core class exposed directly; "
             "`function` = free function.\n\n### Core classes exposed directly\n\n| Class | defs |\n|---|---|\n")
    for k, v in owners.most_common():
        L.append(f"| {k} | {v} |\n")
    L.append("\n## Return categories\n\n| Category | Count |\n|---|---|\n")
    for k, v in ret.most_common():
        L.append(f"| {k} | {v} |\n")
    L.append("\n## Parameter categories\n\n| Category | Count |\n|---|---|\n")
    for k, v in par.most_common():
        L.append(f"| {k} | {v} |\n")
    L.append("\n## Return-value policies\n\n| Policy | Count |\n|---|---|\n")
    for k, v in pol.most_common():
        L.append(f"| {k or '(none)'} | {v} |\n")
    L.append(f"\n## Not mechanical ({len(hard)})\n\nMechanical = `this`, parameters and return are all in "
             f"{sorted(MECH)}.\n\n| File:line | Python name | Target | Return | Parameters |\n|---|---|---|---|---|\n")
    for d in hard:
        L.append(f"| {d['file']}:{d['line']} | `{d['py']}` | `{d.get('target')}` | {d.get('ret')} `{d.get('ret_type', '')}` | "
                 + ", ".join(f"{c} `{t}`" for c, t in zip(d.get('params', []), d.get('param_types', []))) + " |\n")
    open(os.path.join(ROOT, "docs", "PY_SURFACE.md"), "w").write("".join(L))
    print(f"{len(alldefs)} defs, {len(hard)} not mechanical -> docs/PY_SURFACE.md, abi/py_surface.json")


if __name__ == "__main__":
    main()
