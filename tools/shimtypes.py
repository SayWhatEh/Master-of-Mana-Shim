"""Shared type classification for the shim generators (libclang).

A game-object *family* is a game class the shim will proxy or hand out as an opaque handle (DESIGN §4.4).
Its subclasses belong to it: CvUnitAI is a Unit, CvCityAI is a City, and so on.
"""
import clang.cindex as ci

T = ci.TypeKind
K = ci.CursorKind

FAMILY_ROOTS = {
    "CvUnit": "Unit", "CvCity": "City", "CvPlot": "Plot", "CvMap": "Map",
    "CvSelectionGroup": "Group", "CvPlayer": "Player", "CvTeam": "Team", "CvGame": "Game",
    "CvGlobals": "Globals", "CvArea": "Area", "CvDeal": "Deal", "CvPlotGroup": "PlotGroup",
}
FAMILIES = sorted(set(FAMILY_ROOTS.values()))


def family_of_decl(decl, _seen=None):
    """Family of a class declaration (walks base classes), or None."""
    if decl is None or decl.kind not in (K.CLASS_DECL, K.STRUCT_DECL, K.CLASS_TEMPLATE):
        return None
    if decl.spelling in FAMILY_ROOTS:
        return FAMILY_ROOTS[decl.spelling]
    d = decl.get_definition() or decl
    for b in d.get_children():
        if b.kind == K.CXX_BASE_SPECIFIER:
            f = family_of_decl(b.type.get_declaration())
            if f:
                return f
    return None


def strip(t):
    return t.get_canonical()


def describe(t, depth=0, seen=None):
    """How a type carries game objects. Returns a list of findings, each a dict:
    kind: 'ptr' (Family* / Family&: an object passed by address), 'outptr' (Family** / Family*&: callee writes
    a pointer), 'struct' (record by value/pointer/reference containing family pointers in its fields),
    'void' (void* that could hide anything), with 'family' and a 'path' through struct fields."""
    seen = seen or set()
    c = strip(t)
    out = []
    if c.kind in (T.POINTER, T.LVALUEREFERENCE):
        p = strip(c.get_pointee())
        if p.kind == T.VOID:
            return [{"kind": "void", "family": None, "path": ""}]
        if p.kind in (T.POINTER, T.LVALUEREFERENCE):
            pp = strip(p.get_pointee())
            fam = family_of_decl(pp.get_declaration()) if pp.kind == T.RECORD else None
            if fam:
                return [{"kind": "outptr", "family": fam, "path": ""}]
            return []
        if p.kind == T.RECORD:
            fam = family_of_decl(p.get_declaration())
            if fam:
                return [{"kind": "ptr", "family": fam, "path": ""}]
            return [dict(f, kind="struct" if f["kind"] != "void" else "void") for f in fields_of(p, depth, seen)]
        return []
    if c.kind == T.RECORD:
        fam = family_of_decl(c.get_declaration())
        if fam:
            return [{"kind": "byvalue", "family": fam, "path": ""}]
        return [dict(f, kind="struct" if f["kind"] != "void" else "void") for f in fields_of(c, depth, seen)]
    return out


def fields_of(rec_type, depth, seen):
    """Game-object pointers inside a record's fields (and arrays of them), recursively, depth-limited.
    STL containers are left out here: they hold pointers only through their template argument, and
    they're reported separately via template_args()."""
    decl = rec_type.get_declaration()
    name = decl.spelling
    if depth > 3 or name in seen or not name or name.startswith("basic_string") or decl.semantic_parent \
            and decl.semantic_parent.spelling == "std":
        return []
    seen = seen | {name}
    out = []
    d = decl.get_definition()
    if d is None:
        return []
    for f in d.get_children():
        if f.kind != K.FIELD_DECL:
            continue
        ft = strip(f.type)
        while ft.kind in (T.CONSTANTARRAY, T.INCOMPLETEARRAY):
            ft = strip(ft.element_type)
        for g in describe(ft, depth + 1, seen):
            if g["kind"] in ("ptr", "outptr", "void", "struct"):
                out.append({"kind": g["kind"], "family": g["family"],
                            "path": f"{name}::{f.spelling}" + (f".{g['path']}" if g["path"] else "")})
    return out


def family_ptr(t):
    """Family if t is a pointer or reference to a game object (one level), else None."""
    c = strip(t)
    if c.kind in (T.POINTER, T.LVALUEREFERENCE):
        p = strip(c.get_pointee())
        if p.kind == T.RECORD:
            return family_of_decl(p.get_declaration())
    return None


def pointee_ptr_spelling(t):
    """For a reference type `X&`, the spelling of `X*` (const kept), C++03-safe."""
    p = strip(t).get_pointee()
    sp = p.get_canonical().spelling
    while ">>" in sp:
        sp = sp.replace(">>", "> >")
    return sp + " *"
