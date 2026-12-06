#!/usr/bin/env python3
"""Compare two layout dumps from tools/dump_layouts.py (vanilla BTS SDK vs. a mod).

  python3 -I tools/compare_layouts.py vanilla.json mod.json [out.json]

For each class the exe uses, it reports:
  - size change
  - first field whose offset or declaration differs ("first layout break", in bytes)
  - first vftable slot that differs ("first vtable break")

The exe was compiled against the vanilla headers. If the mod changed something and still runs, the exe
can't depend on it: it can't read fields at or past the first layout break, and it can't call virtual
slots at or past the first vtable break through the vtable. The fields and slots before the break are
unchanged, so these results can't rule those out.
"""
import json, sys


def norm_slot(s):
    return s.replace(" [pure]", "")


def first_field_break(a, b):
    fa, fb = a.get("fields") or [], b.get("fields") or []
    for i in range(max(len(fa), len(fb))):
        x = fa[i] if i < len(fa) else None
        y = fb[i] if i < len(fb) else None
        if x != y:
            off = min(v["offset"] for v in (x, y) if v)
            return {"index": i, "offset": off, "vanilla": x and x["decl"], "mod": y and y["decl"]}
    return None


def first_slot_break(a, b):
    va, vb = a.get("vftable") or [], b.get("vftable") or []
    for i in range(max(len(va), len(vb))):
        x = norm_slot(va[i]) if i < len(va) else None
        y = norm_slot(vb[i]) if i < len(vb) else None
        if x != y:
            return {"slot": i, "vanilla": x, "mod": y}
    return None


def main(argv):
    if len(argv) < 3:
        print(__doc__); return 2
    van = json.load(open(argv[1]))["classes"]
    mod = json.load(open(argv[2]))["classes"]
    rows = []
    for c in sorted(van):
        a, b = van[c], mod.get(c, {})
        rows.append({
            "class": c,
            "size_vanilla": a.get("size"), "size_mod": b.get("size"),
            "vft_vanilla": len(a.get("vftable") or []), "vft_mod": len(b.get("vftable") or []),
            "layout_break": first_field_break(a, b),
            "vtable_break": first_slot_break(a, b),
        })
    if len(argv) > 3:
        json.dump(rows, open(argv[3], "w"), indent=1)
    changed = [r for r in rows if r["layout_break"] or r["vtable_break"]]
    print(f"{len(rows)} classes, {len(changed)} changed by the mod\n")
    print(f"{'class':28} {'size v→m':>14} {'vft v→m':>9}  first layout break / first vtable break")
    for r in rows:
        lb, vb = r["layout_break"], r["vtable_break"]
        if not (lb or vb):
            continue
        lbs = f"@{lb['offset']}" if lb else "-"
        vbs = f"slot {vb['slot']}" if vb else "-"
        print(f"{r['class']:28} {str(r['size_vanilla'])+'→'+str(r['size_mod']):>14} "
              f"{str(r['vft_vanilla'])+'→'+str(r['vft_mod']):>9}  {lbs:>8} / {vbs}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
