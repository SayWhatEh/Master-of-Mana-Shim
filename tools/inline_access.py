#!/usr/bin/env python3
"""Which inline header code could the exe have compiled in, and does it touch layout the mod changed?

  python3 -I tools/inline_access.py <vanilla SDK dir> <vanilla layouts.json> <mod layouts.json> <out.json>

The exe was compiled against the vanilla SDK headers. Any member function *defined* in those headers
(in the class body or as an inline in a .h/.inl) may have been compiled into the exe. It then reads
fields or calls virtual slots directly, without going through an export. For every such function on a
class the exe uses (plus any class reachable from those through inline code), this lists:

  - the fields it reads or writes (on `this`), with their offsets in vanilla and in the mod
  - the virtual methods it calls, with their vftable slots in vanilla and in the mod

A function is "SAFE-BY-MOD" when the mod moved something it touches. If the exe used it, the shipped
mod would already misbehave. Otherwise it is "POSSIBLE": the shim must keep that layout and those slots
for any object the exe can reach, or prove the exe doesn't use the function.
"""
import json, os, sys, tempfile, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dump_layouts as dl
import clang.cindex as ci

ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))
K = ci.CursorKind


def field_map(layouts):
    """class -> {field name: offset}, from the record dumps (direct members only)."""
    out = {}
    for c, v in layouts.items():
        m = {}
        for f in v.get("fields") or []:
            d = f["decl"]
            if d.startswith("(") or "(primary base)" in d or "(base)" in d:
                continue
            m[d.split()[-1]] = f["offset"]
        out[c] = m
    return out


def slot_of(layouts, cls, meth):
    vt = (layouts.get(cls) or {}).get("vftable") or []
    for i, s in enumerate(vt):
        if re.search(r"::" + re.escape(meth) + r"\(", s):
            return i
    return None


def main(argv):
    if len(argv) < 5:
        print(__doc__); return 2
    src, vjson, mjson, out = argv[1:5]
    van = json.load(open(vjson))["classes"]; mod = json.load(open(mjson))["classes"]
    classes = sorted(van)
    vf, mf = field_map(van), field_map(mod)
    with tempfile.TemporaryDirectory() as td:
        args, probe = dl.prepare(os.path.abspath(src), classes, td)
        tu = ci.Index.create().parse(probe, args=["--driver-mode=cl"] + args,
                                     options=ci.TranslationUnit.PARSE_SKIP_FUNCTION_BODIES * 0)
        errs = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
        hdr_root = os.path.join(td, "src")
        results = {}

        def owner_class(cur):
            p = cur.semantic_parent
            return p.spelling if p is not None and p.kind in (K.CLASS_DECL, K.STRUCT_DECL, K.CLASS_TEMPLATE) else None

        def walk(node, acc, this_cls):
            for ch in node.get_children():
                if ch.kind == K.MEMBER_REF_EXPR and ch.referenced is not None:
                    ref = ch.referenced
                    if ref.kind == K.FIELD_DECL:
                        acc["fields"].add((owner_class(ref), ref.spelling))
                    elif ref.kind == K.CXX_METHOD and ref.is_virtual_method():
                        acc["virtuals"].add((owner_class(ref), ref.spelling))
                walk(ch, acc, this_cls)

        for cur in tu.cursor.walk_preorder():
            if cur.kind not in (K.CXX_METHOD, K.CONSTRUCTOR, K.DESTRUCTOR) or not cur.is_definition():
                continue
            loc = cur.location.file
            if loc is None or not loc.name.startswith(hdr_root):
                continue   # only the SDK's own headers (not STL, Boost, PSDK, or the probe)
            cls = owner_class(cur)
            if cls is None:
                continue
            acc = {"fields": set(), "virtuals": set()}
            walk(cur, acc, cls)
            if not acc["fields"] and not acc["virtuals"]:
                continue
            key = f"{cls}::{cur.spelling}({', '.join(a.type.spelling for a in cur.get_arguments())})"
            fields, virt, moved = [], [], False
            for (oc, fn) in sorted(acc["fields"], key=lambda x: (x[0] or "", x[1])):
                vo = vf.get(oc, {}).get(fn); mo = mf.get(oc, {}).get(fn)
                known = oc in van
                ch = known and (vo != mo)
                moved |= bool(ch)
                fields.append({"class": oc, "field": fn, "off_vanilla": vo, "off_mod": mo, "changed": ch})
            for (oc, mn) in sorted(acc["virtuals"], key=lambda x: (x[0] or "", x[1])):
                vs = slot_of(van, oc, mn); ms = slot_of(mod, oc, mn)
                ch = oc in van and vs != ms
                moved |= bool(ch)
                virt.append({"class": oc, "method": mn, "slot_vanilla": vs, "slot_mod": ms, "changed": ch})
            results[key] = {"class": cls, "file": os.path.basename(loc.name), "line": cur.location.line,
                            "exe_class": cls in van, "verdict": "SAFE-BY-MOD" if moved else "POSSIBLE",
                            "fields": fields, "virtuals": virt}
    json.dump({"errors": [str(e) for e in errs[:50]], "functions": results}, open(out, "w"), indent=1)
    print(f"parse errors: {len(errs)}; inline functions touching state: {len(results)}")
    for e in errs[:5]:
        print("  ", e)
    by = {}
    for k, r in results.items():
        by.setdefault((r["exe_class"], r["verdict"]), []).append(k)
    for (ex, vd), ks in sorted(by.items()):
        print(f"  exe-used class={ex!s:5} {vd:12} {len(ks)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
