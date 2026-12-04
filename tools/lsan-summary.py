#!/usr/bin/env python3
"""Sum up the leak reports of a sanitizer run, by where XTrkCAD allocated.

Usage: lsan-summary.py <dir> [<count>]

<dir> holds the reports a run with ASAN_OPTIONS=log_path=<dir>/asan wrote, one
file per process (asan.<pid>). Each leak is put under the first frame of its
stack that is in XTrkCAD's own source (a path with /app/ in it), passing over
MyMalloc(), MyRealloc() and MyStrdup(), so a leak through them is put under
their caller. Leaks with no such frame (GTK's, GLib's, fontconfig's own) are
left out. It prints the <count> largest places (default 40), one a line:

    Dir|Ind  <bytes>B  <leaks>x  <processes>proc  <function> <file>

Dir and Ind are LSan's direct and indirect leaks. Compare a place's leaks with
its processes: memory kept until the program exits shows up about once in
every process, while a real leak grows with what the test does. The developer
guide's "Leak reports that are expected" (testing.md) lists the places to
expect (Development Issues #112).
"""

import collections
import glob
import os
import re
import sys

WRAPPERS = {"MyMalloc", "MyRealloc", "MyStrdup"}
RECORD = re.compile(r"\s*(Direct|Indirect) leak of (\d+) byte")
FRAME = re.compile(r"#\d+ 0x[0-9a-f]+ in (\S+) (\S+)")


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    logdir = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) == 3 else 40
    files = glob.glob(os.path.join(logdir, "asan.*"))
    if not files:
        sys.exit(f"{logdir}: no asan.* reports")

    places = collections.defaultdict(lambda: [0, 0, set()])
    for path in files:
        with open(path, errors="replace") as f:
            text = f.read()
        for record in text.split("\n\n"):
            m = RECORD.match(record)
            if not m:
                continue
            for function, location in FRAME.findall(record):
                if "/app/" not in location or function in WRAPPERS:
                    continue
                # From app/ on, without the column
                where = "app/" + location.split("/app/", 1)[1]
                where = re.sub(r":\d+$", "", where)
                place = places[(m.group(1)[:3], function, where)]
                place[0] += int(m.group(2))
                place[1] += 1
                place[2].add(path)
                break

    print(f"{len(files)} processes")
    biggest = sorted(places.items(), key=lambda item: -item[1][0])[:count]
    for (kind, function, where), (size, leaks, procs) in biggest:
        print(f"{kind} {size:9d}B {leaks:6d}x {len(procs):4d}proc {function} {where}")


if __name__ == "__main__":
    main()
