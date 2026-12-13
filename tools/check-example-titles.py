#!/usr/bin/env python3
"""Check that the example layouts' parts still match the parameter files.

A turnout or structure in a layout keeps the title of the part it was placed
from. XTrkCAD finds the part again by that title, exactly: Flip of a turnout
(FindCompound() in compound.c), Manage > Update Turnouts and Structures
(dcmpnd.c) and the parts list. When a part is renamed in a parameter file, or
its shape changes, the examples that use it quietly stop matching
(Development Issues #84). This check fails on either:

  nodef     no part of the object's scale has its title
  geometry  the part is found, but Update Turnouts would refuse it: an end
            point is not where the object has it (the check in
            CheckCompoundEndPoint() and RefreshCompound1(), dcmpnd.c).
            Turnouts only; a structure has no end points to compare.

Objects that are known not to match are listed in
tools/check-example-titles-exceptions.txt, with the reason. An exception that
matches nothing any more fails too, so the list stays true.

usage: tools/check-example-titles.py [--self-test | --write-exceptions]
       (from the repository root)
  --write-exceptions  rewrite the entries of the exceptions file from what is
                      found now, keeping its header; read the diff before
                      committing it
"""
import collections
import glob
import math
import os
import re
import sys
import tempfile

PARAMS = "app/lib/params"
EXAMPLES = "app/lib/examples"
EXCEPTIONS = "tools/check-example-titles-exceptions.txt"

# connectDistance and connectAngle's defaults (track.c); Update Turnouts
# compares end points with them
CONNECT_DISTANCE = 0.1
CONNECT_ANGLE = 1.0

HEADER = re.compile(r'^(TURNOUT|STRUCTURE)\s+(.*?)"((?:[^"]|"")*)"')


def unquote(title):
    return title.replace('""', '"')


def blocks(path):
    """Yield (type, header fields, title, body lines) for each part or object."""
    cur = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            m = HEADER.match(line)
            if m and not line[:1].isspace():
                cur = (m.group(1), m.group(2).split(), unquote(m.group(3)), [])
                continue
            if cur is not None:
                if line.strip().startswith("END"):
                    yield cur
                    cur = None
                else:
                    cur[3].append(line)


def param_ends(lines):
    ends = []
    for t in (l.split() for l in lines):
        if t and t[0] == "E":
            try:
                ends.append((float(t[1]), float(t[2]), float(t[3])))
            except (ValueError, IndexError):
                return None
    return ends


def layout_ends(lines):
    ends = []
    for t in (l.split() for l in lines):
        if t and t[0] in ("T", "T4"):
            ends.append((float(t[2]), float(t[3]), float(t[4])))
        elif t and t[0] in ("E", "E4"):
            ends.append((float(t[1]), float(t[2]), float(t[3])))
    return ends


def end_matches(ends, orig, angle, part, i, j, flip):
    """CheckCompoundEndPoint(): object end i against the part's end j."""
    x, y, a = ends[i]
    r = math.radians(-angle)
    dx, dy = x - orig[0], y - orig[1]
    px = dx * math.cos(r) + dy * math.sin(r)
    py = -dx * math.sin(r) + dy * math.cos(r)
    if flip:
        py = -py
    tx, ty, ta = part[j]
    if math.hypot(px - tx, py - ty) > CONNECT_DISTANCE:
        return False
    a2 = 180.0 - ta if flip else ta
    return (a - angle - a2 + CONNECT_ANGLE / 2.0) % 360.0 <= CONNECT_ANGLE


def update_accepts(ends, orig, angle, part):
    """RefreshCompound1()'s end point test, including its flipped and
    reordered cases."""
    n = len(ends)
    if part is None or n != len(part):
        return False
    bad = [e for e in range(n)
           if not end_matches(ends, orig, angle, part, e, e, False)]
    if not bad:
        return True
    if bad[0] == 0:
        return False
    if n == 2:
        return end_matches(ends, orig, angle, part, 1, 1, True)
    if n == 3:
        return (end_matches(ends, orig, angle, part, 1, 2, False) and
                end_matches(ends, orig, angle, part, 2, 1, False))
    if n == 4:
        return all(end_matches(ends, orig, angle, part, i, j, False)
                   for i, j in ((1, 3), (2, 2), (3, 1)))
    return False


def escape(title):
    return title.replace("\\", "\\\\").replace("\t", "\\t")


def find_problems(root):
    """Return {(kind, example, scale, title): object count}."""
    parts = {}
    for path in glob.glob(os.path.join(root, PARAMS, "*.xtp")):
        for kind, fields, title, body in blocks(path):
            if fields:
                parts.setdefault((kind, fields[0], title), param_ends(body))
    problems = collections.Counter()
    # the examples folder and its sub-folders (Development Issues #129)
    for path in sorted(glob.glob(os.path.join(root, EXAMPLES, "**", "*.xtc"),
                                 recursive=True)):
        name = os.path.basename(path)
        for kind, fields, title, body in blocks(path):
            # index layer options position linetype scale visible x y [elev] angle
            if len(fields) < 10:
                continue
            scale = fields[5]
            key = (kind, scale, title)
            if key not in parts:
                problems[("nodef", name, scale, title)] += 1
                continue
            ends = layout_ends(body)
            if kind == "TURNOUT" and ends and not update_accepts(
                    ends, (float(fields[7]), float(fields[8])),
                    float(fields[-1]), parts[key]):
                problems[("geometry", name, scale, title)] += 1
    return problems


def read_exceptions(path):
    entries, header = set(), []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                if not entries:
                    header.append(line)
                continue
            fields = line.split("\t")
            if len(fields) != 4:
                sys.exit(f"{path}: bad line (4 tab-separated fields): {line!r}")
            entries.add(tuple(fields))
    return entries, header


def check(root, write=False):
    problems = find_problems(root)
    found = {(k, f, s, escape(t)): n for (k, f, s, t), n in problems.items()}
    path = os.path.join(root, EXCEPTIONS)
    known, header = read_exceptions(path) if os.path.exists(path) else (set(), [])
    if write:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(header).rstrip("\n") + "\n\n")
            last = None
            for e in sorted(found, key=lambda e: (e[1].lower(), e[0], e[2], e[3])):
                if e[1] != last:
                    if last is not None:
                        f.write("\n")
                    last = e[1]
                f.write("\t".join(e) + "\n")
        print(f"wrote {len(found)} entries to {EXCEPTIONS}")
        return 0
    new = sorted(set(found) - known)
    stale = sorted(known - set(found))
    for kind, name, scale, title in new:
        what = ("no part of this scale has this title" if kind == "nodef" else
                "the part's end points no longer match (Update Turnouts would refuse it)")
        print(f"FAIL: {name}: [{scale}] \"{title}\" "
              f"({found[(kind, name, scale, title)]} object(s)): {what}")
    for kind, name, scale, title in stale:
        print(f"FAIL: {EXCEPTIONS}: {kind} {name} [{scale}] \"{title}\" "
              f"matches nothing now; remove it")
    if new or stale:
        print(f"\n{len(new)} new problem(s), {len(stale)} stale exception(s). "
              f"Fix the example (the part's new title), or, if the part is "
              f"really gone or the object is meant to differ, add it to "
              f"{EXCEPTIONS}.")
        return 1
    print(f"OK: every example part matches its parameter file, "
          f"{len(known)} known exceptions")
    return 0


SELF_TEST_PARAMS = '''\
TURNOUT HO "Maker\tLeft\t1"
\tP "Normal" 1
\tE 0.000000 0.000000 270.000000
\tE 6.000000 0.000000 90.000000
\tE 6.000000 0.500000 80.000000
\tEND
TURNOUT HO "Maker\tStraight\t2"
\tE 0.000000 0.000000 270.000000
\tE 5.000000 0.000000 90.000000
\tEND
STRUCTURE HO "Maker\tHouse\t3"
\tL 0 0 0.000000 0.000000 1.000000 1.000000 0
\tEND
'''

# A turnout placed at (10, 20) turned 90 degrees (clockwise, as XTrkCAD
# turns), so its ends are rotated into the layout; a straight with the right length and one 1" too short; a
# house; a renamed part; and an excepted one.
SELF_TEST_LAYOUT = '''\
VERSION 12
TURNOUT 1 0 0 0 0 HO 2 10.000000 20.000000 0 90.000000 "Maker\tLeft\t1"
\tE 10.000000 20.000000 0.000000
\tE 10.000000 14.000000 180.000000
\tE 10.500000 14.000000 170.000000
\tEND
TURNOUT 2 0 0 0 0 HO 2 0.000000 0.000000 0 0.000000 "Maker\tStraight\t2"
\tE 0.000000 0.000000 270.000000
\tE 5.000000 0.000000 90.000000
\tEND
TURNOUT 3 0 0 0 0 HO 2 0.000000 0.000000 0 0.000000 "Maker\tStraight\t2"
\tE 0.000000 0.000000 270.000000
\tE 4.000000 0.000000 90.000000
\tEND
STRUCTURE 4 0 0 0 0 HO 2 3.000000 3.000000 0 0.000000 "Maker\tHouse\t3"
\tEND
TURNOUT 5 0 0 0 0 HO 2 0.000000 0.000000 0 0.000000 "Maker\tOld Name\t2"
\tE 0.000000 0.000000 270.000000
\tE 5.000000 0.000000 90.000000
\tEND
STRUCTURE 6 0 0 0 0 HO 2 3.000000 3.000000 0 0.000000 "Home\tShed\t"
\tEND
'''


def self_test():
    with tempfile.TemporaryDirectory() as root:
        for d in (PARAMS, EXAMPLES, "tools"):
            os.makedirs(os.path.join(root, d))

        def write(rel, text):
            with open(os.path.join(root, rel), "w", encoding="utf-8") as f:
                f.write(text)

        write(os.path.join(PARAMS, "test.xtp"), SELF_TEST_PARAMS)
        write(os.path.join(EXAMPLES, "test.xtc"), SELF_TEST_LAYOUT)
        got = find_problems(root)
        want = {("geometry", "test.xtc", "HO", "Maker\tStraight\t2"): 1,
                ("nodef", "test.xtc", "HO", "Maker\tOld Name\t2"): 1,
                ("nodef", "test.xtc", "HO", "Home\tShed\t"): 1}
        fails = 0
        if dict(got) != want:
            print(f"FAIL: self-test found {dict(got)}, expected {want}")
            fails += 1
        # Every problem listed: passes. One missing, one stale: fails.
        write(EXCEPTIONS, "# header\n" + "".join(
            "\t".join((k, f, s, escape(t))) + "\n" for k, f, s, t in want))
        if check(root) != 0:
            print("FAIL: self-test: fails with every problem excepted")
            fails += 1
        write(EXCEPTIONS, "# header\n"
              "nodef\ttest.xtc\tHO\tHome\\tShed\\t\n"
              "nodef\ttest.xtc\tHO\tMaker\\tGone\\t9\n")
        if check(root) == 0:
            print("FAIL: self-test: passes with a problem not excepted "
                  "and a stale exception")
            fails += 1
    print("self-test " + ("FAILED" if fails else "passed"))
    return 1 if fails else 0


if __name__ == "__main__":
    if "--self-test" in sys.argv[1:]:
        sys.exit(self_test())
    sys.exit(check(".", write="--write-exceptions" in sys.argv[1:]))
