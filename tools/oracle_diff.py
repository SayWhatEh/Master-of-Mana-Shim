#!/usr/bin/env python3
"""Compare oracle runs (DESIGN.md §8).

Each game session appends a run to <mod>/Oracle/oracle.log, starting with a '# run start, build=...' line.

  python3 -I tools/oracle_diff.py oracle.log                  # list runs, compare the last two
  python3 -I tools/oracle_diff.py oracle.log 1 3              # compare run 1 with run 3 (1-based)
  python3 -I tools/oracle_diff.py a.log b.log                 # compare the last run in each file

Turns that only one run reached are ignored. The comparison covers the turns both runs played.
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


def compare(a, b):
    common = [t for t in a["order"] if t in b["turns"]]
    if not common:
        print("No turns in common.")
        return 2
    for t in common:
        la, lb = a["turns"][t], b["turns"][t]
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
