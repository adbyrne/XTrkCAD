#!/usr/bin/env python3
"""Check that the example layouts' two lists are complete and current.

The examples folder's README.txt and the User Guide's "Example layouts" page
(app/doc/examples.dox) say, for each example layout, what it is and where it
comes from (Development Issues #129). This check fails when either of them

  - leaves out an example: a .xtc file in app/lib/examples or one of its
    sub-folders whose path, relative to app/lib/examples, isn't in the list;
  - names an example that isn't there any more: a path ending in .xtc that
    no file has.

A path in a sub-folder is written with "/" ("Utilities/Control-Panels.xtc").
The User Guide page writes each file in <b>...</b>, the README at the start
of an entry line; any mention counts.

usage: tools/check-examples-listed.py [--self-test] [root]
       root is the repository root, default the current directory
"""
import glob
import html
import os
import re
import sys
import tempfile

EXAMPLES = "app/lib/examples"
LISTS = ("app/lib/examples/README.txt", "app/doc/examples.dox")

# a file name as the lists write it: anything up to ".xtc", not across a
# comma, a tag or the start of a line
MENTION = re.compile(r'(?:^|[\s,>])([^\s,<>"]?[^,<>\n"]*?\.xtc)\b')


def examples(root):
    base = os.path.join(root, EXAMPLES)
    paths = glob.glob(os.path.join(base, "**", "*.xtc"), recursive=True)
    return {os.path.relpath(p, base).replace(os.sep, "/") for p in paths}


def mentioned(text, files):
    """The example paths a list names: each known file found in the text,
    plus each other .xtc name it mentions (a file that is gone)."""
    text = html.unescape(text)
    found = {f for f in files if f in text}
    names = set()
    for m in MENTION.finditer(text):
        name = m.group(1).strip()
        # "Showcase layouts/psr.xtc" is psr.xtc in the folder, not a gone file
        if any(f == name or f.endswith("/" + name) or name.endswith(f)
               for f in found):
            continue
        names.add(name)
    return found, names


def check(root):
    files = examples(root)
    if not files:
        return ["no example layouts found under %s" % EXAMPLES]
    problems = []
    for lst in LISTS:
        with open(os.path.join(root, lst), encoding="utf-8") as f:
            found, gone = mentioned(f.read(), files)
        for name in sorted(files - found):
            problems.append("%s: %s is not listed" % (lst, name))
        for name in sorted(gone):
            problems.append("%s: %s is listed, but there is no such example"
                            % (lst, name))
    return problems


def self_test():
    def write(root, path, text=""):
        path = os.path.join(root, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    with tempfile.TemporaryDirectory() as root:
        write(root, EXAMPLES + "/a.xtc")
        write(root, EXAMPLES + "/Sub dir/b c.xtc")
        write(root, LISTS[0], "a.xtc\n    A.\nSub dir/b c.xtc\n    B.\n")
        write(root, LISTS[1],
              "- <b>a.xtc</b>: A.\n- <b>Sub dir/b c.xtc</b>: B.\n")
        assert check(root) == [], check(root)

        # a new example in neither list
        write(root, EXAMPLES + "/Sub dir/new.xtc")
        assert check(root) == [
            LISTS[0] + ": Sub dir/new.xtc is not listed",
            LISTS[1] + ": Sub dir/new.xtc is not listed"], check(root)
        os.remove(os.path.join(root, EXAMPLES, "Sub dir", "new.xtc"))

        # an example moved to a folder, the list still has the old path
        write(root, LISTS[0], "a.xtc, b c.xtc\n    A, B.\n")
        assert check(root) == [
            LISTS[0] + ": Sub dir/b c.xtc is not listed",
            LISTS[0] + ": b c.xtc is listed, but there is no such example"], \
            check(root)

        # a removed example still listed
        write(root, LISTS[0], "a.xtc\nSub dir/b c.xtc\ngone.xtc\n")
        assert check(root) == [
            LISTS[0] + ": gone.xtc is listed, but there is no such example"], \
            check(root)
    print("self-test passed")


def main(argv):
    args = argv[1:]
    if args and args[0] == "--self-test":
        self_test()
        return 0
    root = args[0] if args else "."
    problems = check(root)
    for p in problems:
        print("FAIL: " + p)
    if problems:
        print("\nAdd each example to both lists, in its group, with its "
              "path in app/lib/examples, and remove the ones that are gone.")
        return 1
    print("OK: both lists name all %d example layouts" % len(examples(root)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
