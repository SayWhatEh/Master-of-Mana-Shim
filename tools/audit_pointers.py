#!/usr/bin/env python3
"""Audit every place a game object can cross the shim boundary (Phase 3b.3, DESIGN §4.4).

  python3 -I tools/audit_pointers.py [--src "Dev Source"] [--out docs/POINTER_AUDIT.md] [--json abi/pointer_audit.json]

Crossing sites:
  exe -> core: exported member's `this`; export parameters; return values of the exe's interface methods
  core -> exe: export return values; interface method parameters
  both ways:  out-parameters (Family** / Family*&), structs carrying family pointers, void*
"""
import argparse, collections, glob, json, os, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=os.path.join(ROOT, "Dev Source"))
    ap.add_argument("--manifest", default=os.path.join(ROOT, "abi/exe_imports.json"))
    ap.add_argument("--out", default=os.path.join(ROOT, "docs/POINTER_AUDIT.md"))
    ap.add_argument("--json", default=os.path.join(ROOT, "abi/pointer_audit.json"))
    a = ap.parse_args()

    import clang.cindex as ci
    import dump_layouts as dl
    import gen_ifaces
    from shimtypes import describe, family_of_decl, K
    ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))

    td = tempfile.mkdtemp()
    args, probe = dl.prepare(os.path.abspath(a.src), [], td)
    headers = sorted(os.path.basename(h) for h in glob.glob(os.path.join(a.src, "CvDLL*IFaceBase.h")))
    with open(probe, "a") as f:
        for h in headers:
            f.write(f'#include "{h}"\n')
    tu = ci.Index.create().parse(probe, args=["--driver-mode=cl"] + args)
    errs = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
    if errs:
        sys.exit("parse errors:\n" + "\n".join(str(e) for e in errs[:10]))

    names = sorted({s["mangled"] for s in json.load(open(a.manifest))["symbols"]})
    want = set(names)
    decl = {}
    srcdir = os.path.join(td, "src")
    iface_classes = collections.OrderedDict()
    for c in tu.cursor.walk_preorder():
        if c.kind in (K.CXX_METHOD, K.CONSTRUCTOR, K.DESTRUCTOR, K.FUNCTION_DECL, K.CONVERSION_FUNCTION):
            try:
                m = c.mangled_name
            except Exception:
                m = None
            if m in want and m not in decl:
                decl[m] = c
        if c.kind in (K.CLASS_DECL, K.STRUCT_DECL) and c.is_definition() and c.location.file \
                and c.location.file.name.startswith(srcdir):
            fn = os.path.basename(c.location.file.name)
            if fn.startswith("CvDLL") and "IFaceBase" in fn and c.spelling not in iface_classes:
                iface_classes[c.spelling] = c

    sites = []   # dict: side, where, dir, kind, family, path, sig

    def add(side, where, direction, findings, sig):
        for f in findings:
            sites.append({"side": side, "where": where, "dir": direction, "kind": f["kind"],
                          "family": f["family"], "path": f["path"], "sig": sig})

    # ---- exports (exe calls core) ----
    for n in names:
        c = decl.get(n)
        if c is None:
            continue
        sig = c.displayname
        owner = c.semantic_parent
        where = (owner.spelling + "::" if c.kind != K.FUNCTION_DECL else "") + c.spelling
        if c.kind in (K.CXX_METHOD, K.CONSTRUCTOR, K.DESTRUCTOR, K.CONVERSION_FUNCTION) and not \
                (c.kind == K.CXX_METHOD and c.is_static_method()):
            fam = family_of_decl(owner)
            if fam:
                add("export", where, "exe->core", [{"kind": "this", "family": fam, "path": ""}], sig)
        for i, p in enumerate(c.get_arguments()):
            fs = describe(p.type)
            add("export", f"{where} param {i}", "exe->core", [f for f in fs if f["kind"] != "outptr"], sig)
            add("export", f"{where} param {i}", "core->exe", [f for f in fs if f["kind"] == "outptr"], sig)
        if c.kind not in (K.CONSTRUCTOR, K.DESTRUCTOR):
            add("export", f"{where} return", "core->exe", describe(c.result_type), sig)

    # ---- interface virtuals (core calls exe) ----
    for cn, c in iface_classes.items():
        for m in gen_ifaces.virtuals(c):
            sig = m.displayname
            where = f"{cn}::{m.spelling}"
            for i, p in enumerate(m.get_arguments()):
                fs = describe(p.type)
                add("iface", f"{where} param {i}", "core->exe", [f for f in fs if f["kind"] != "outptr"], sig)
                add("iface", f"{where} param {i}", "exe->core", [f for f in fs if f["kind"] == "outptr"], sig)
            add("iface", f"{where} return", "exe->core", describe(m.result_type), sig)

    # de-duplicate (a virtual inherited by several wrapper classes is one site per wrapper; keep them)
    json.dump(sites, open(a.json, "w"), indent=1)

    by = collections.Counter((s["side"], s["dir"], s["kind"]) for s in sites)
    fam = collections.Counter((s["family"] or "-", s["kind"]) for s in sites)
    with open(a.out, "w") as f:
        f.write("# Game-object pointer crossings\n\nGenerated by `tools/audit_pointers.py` from `Dev Source` "
                "headers and the ABI manifest. Do not edit. Machine-readable: `abi/pointer_audit.json`.\n\n"
                "Kinds: **this** (exported member called on an object), **ptr** (object passed by pointer or "
                "reference), **outptr** (`Family**` / `Family*&`: callee writes a pointer), **struct** "
                "(record whose fields hold family pointers), **byvalue** (game object copied by value), "
                "**void** (`void*`: could hide anything).\n\n")
        f.write(f"Total crossing sites: **{len(sites)}**\n\n## By side, direction and kind\n\n"
                "| Side | Direction | Kind | Sites |\n|---|---|---|---|\n")
        for (side, d, k), v in sorted(by.items()):
            f.write(f"| {side} | {d} | {k} | {v} |\n")
        f.write("\n## By family\n\n| Family | Kind | Sites |\n|---|---|---|\n")
        for (fm, k), v in sorted(fam.items()):
            f.write(f"| {fm} | {k} | {v} |\n")
        for title, pred in (("Out-parameters", lambda s: s["kind"] == "outptr"),
                            ("Structs carrying game-object pointers", lambda s: s["kind"] == "struct"),
                            ("Game objects by value", lambda s: s["kind"] == "byvalue"),
                            ("void* crossings", lambda s: s["kind"] == "void")):
            rows = [s for s in sites if pred(s)]
            f.write(f"\n## {title} ({len(rows)})\n\n")
            if rows:
                f.write("| Side | Direction | Site | Family | Field path |\n|---|---|---|---|---|\n")
                for s in rows:
                    f.write(f"| {s['side']} | {s['dir']} | `{s['where']}` | {s['family'] or ''} | "
                            f"{('`' + s['path'] + '`') if s['path'] else ''} |\n")
    print(f"{len(sites)} crossing sites -> {os.path.relpath(a.out, ROOT)}")
    for (side, d, k), v in sorted(by.items()):
        print(f"  {side:6} {d:10} {k:8} {v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
