#!/usr/bin/env python3
"""Compare oracle runs (DESIGN.md §8).

Each game session appends a run to <mod>/Oracle/oracle.log, starting with a '# run start, build=...' line.

  python3 -I tools/oracle_diff.py oracle.log                  # list runs, compare the last two
  python3 -I tools/oracle_diff.py oracle.log 1 3              # compare run 1 with run 3 (1-based)
  python3 -I tools/oracle_diff.py a.log b.log                 # compare the last run in each file

Turns that only one run reached are ignored. The sync checksum is compared only when both runs logged the
same turn slice % 4 (the checksum depends on it, and the slice is a real-time counter). The comparison covers the turns both runs played.
Exit status: 0 = identical, 1 = differs, 2 = usage/data error.
"""
import sys


def runs_of(path):
    runs, cur = [], None
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if line.startswith("# run start"):
                cur = {"build": line.split("build=", 1)[-1], "turns": {}, "order": []}
                runs.append(cur)
                continue
            if not line or line.startswith("#"):
                continue
            if cur is None:  # log written before headers existed
                cur = {"build": "?", "turns": {}, "order": []}
                runs.append(cur)
            if line.startswith("L "):  # load line: compared as turn -1
                cur["turns"][-1] = [line]
                cur["order"].append(-1)
                continue
            if line.startswith("T "):
                turn = int(line.split()[1])
                cur["turns"][turn] = [line]
                cur["order"].append(turn)
            elif cur["order"]:
                cur["turns"][cur["order"][-1]].append(line)
    return runs


def describe(runs, path):
    print(f"{path}: {len(runs)} run(s)")
    for i, r in enumerate(runs, 1):
        t = r["order"]
        span = f"turns {t[0]}-{t[-1]} ({len(t)})" if t else "no turns"
        print(f"  run {i}: build={r['build']}  {span}")


def _comparable(la, lb):
    """The game's sync checksum mixes in different state depending on turn slice % 4, and the turn slice
    counts real-time updates. So compare 'checksum=' only when both runs logged the same slice % 4.
    Otherwise (or for old logs without 'slice='), drop it and the slice from both lines."""
    if not la or not lb or not la[0].startswith("T ") or not lb[0].startswith("T "):
        return la, lb
    def kv(line):
        return dict(t.split("=", 1) for t in line.split()[2:] if "=" in t)
    ka, kb = kv(la[0]), kv(lb[0])
    same_phase = "slice" in ka and "slice" in kb and int(ka["slice"]) % 4 == int(kb["slice"]) % 4
    def strip(line, drop):
        return " ".join(t for t in line.split() if t.split("=", 1)[0] not in drop)
    drop = {"slice"} if same_phase else {"slice", "checksum"}
    return [strip(la[0], drop)] + la[1:], [strip(lb[0], drop)] + lb[1:]


def compare(a, b):
    common = [t for t in a["order"] if t in b["turns"]]
    if not common:
        print("No turns in common.")
        return 2
    for t in common:
        la, lb = _comparable(a["turns"][t], b["turns"][t])
        if la != lb:
            print(f"DIFFER at turn {t} (first of {len(common)} common turns)")
            for x, y in zip(la + [""] * (len(lb) - len(la)), lb + [""] * (len(la) - len(lb))):
                if x != y:
                    print(f"  A: {x}\n  B: {y}")
            return 1
    print(f"IDENTICAL over {len(common)} common turns ({common[0]}-{common[-1]})")
    return 0


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    if len(argv) >= 3 and not argv[2].isdigit():
        ra, rb = runs_of(argv[1]), runs_of(argv[2])
        describe(ra, argv[1]); describe(rb, argv[2])
        if not ra or not rb:
            return 2
        return compare(ra[-1], rb[-1])
    runs = runs_of(argv[1])
    describe(runs, argv[1])
    if len(argv) >= 4:
        i, j = int(argv[2]) - 1, int(argv[3]) - 1
    else:
        i, j = len(runs) - 2, len(runs) - 1
    if i < 0 or j >= len(runs) or i == j:
        print("Need two runs to compare.")
        return 2
    print(f"Comparing run {i + 1} with run {j + 1}")
    return compare(runs[i], runs[j])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
