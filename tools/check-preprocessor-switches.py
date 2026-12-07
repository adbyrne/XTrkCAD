#!/usr/bin/env python3
"""Catch code that is never compiled, before it is added (Development Issues #123).

Fails on:
  - "#if 0" (and "#elif 0"): code switched off for good. Delete it; version
    control keeps it.
  - a "#if", "#ifdef", "#ifndef" or "#elif" testing a symbol nothing defines.
    "#ifdef DEBUG" looked like a debug-build switch for years, but CMake's
    Debug build never defined it, so the code under it was never built.

A symbol counts as defined when anything in the repository defines it: a
"#define" in any source or header (vendored and generated ones included), a
"#cmakedefine", or a CMake compile definition (add_compile_definitions(),
target_compile_definitions(), the payload of a generator expression in
them). Or when the compiler, the platform or a library defines it
(EXTERNAL, below). A switch you turn on by editing a "#define" counts if
the "#define" is in the source, commented out or not: "// #define DTO_DEBUG
DTO_NORMAL" keeps DTO_DEBUG. One you turn on another way is in SWITCHES.
The debugging ones are in the developer guide, testing.md, "Compile-time
debugging switches".

Scope: our C code under app/. Not vendored code, which keeps upstream's
switches: cJSON, wrapbox, dirent, and Raph Levien's Spiro files in cornu/.

Usage: tools/check-preprocessor-switches.py [--list | --self-test]
  --list       print every symbol tested, with where it is defined.
  --self-test  check the scanner itself on snippets with known answers.
Run from the repository root. Exit status 1 if anything was found.
"""

import os
import re
import subprocess
import sys

# Our C sources: what git tracks under app/, minus vendored code.
SOURCE_RE = re.compile(r'^app/.*\.(c|h|cpp)(\.in)?$')
VENDORED = (
    'app/cJSON/',
    'app/wlib/gtk3lib/wrapbox/',
    'app/tools/dirent.',
    'app/cornu/bezctx.c', 'app/cornu/bezctx.h', 'app/cornu/bezctx_intf.h',
    'app/cornu/spiro.c', 'app/cornu/spiro.h',
    'app/cornu/spiroentrypoints.c', 'app/cornu/spiroentrypoints.h',
    'app/cornu/zmisc.h',
    'app/bin/include/utlist.h',             # uthash
    'app/bin/include/win32/dirent.h',       # Toni Ronkko's dirent
)

# Debugging switches with no "#define" in the source: you turn them on with
# a -D of your own. Keep them in step with testing.md, "Compile-time
# debugging switches".
SWITCHES = {
    'LOG_CHECK_COVERAGE',   # misc.h: log every CHECK() that runs
    'MEMWATCH',             # partcatalog.c: RunMemoryTest() under memwatch
}

# Waiting for its step of Development Issues #123: remove the entry with the
# code. fileio.c comes last, after Martin's fix-autosave-gtk3 merges.
PENDING = {
    ('app/bin/fileio.c', 'LATER'),
    ('app/bin/fileio.c', 'DEBUG'),
}

# Defined outside the repository: by the compiler, the platform, the C
# library, GTK/GLib, or a library found at configure time. Add a symbol here
# only when you know what defines it, with that in the comment.
EXTERNAL = {
    # compilers
    '__GNUC__', '__GNUC_MINOR__', '__clang__', '_MSC_VER', '__MINGW32__',
    '__MINGW64__', '__cplusplus', '__STDC_VERSION__', '__has_attribute',
    '__has_builtin', '__has_include', '__SANITIZE_ADDRESS__',
    '__has_feature',
    # platforms
    'WIN32', '_WIN32', '_WIN64', 'WINDOWS', '__APPLE__', '__MACH__',
    '__linux__', 'linux', '__unix__', '__FreeBSD__', '__CYGWIN__',
    '__x86_64__', '__aarch64__', '__arm64__', '_M_ARM64', '_M_X64',
    'UNICODE', '_UNICODE',
    # C library and POSIX headers
    'NDEBUG', 'EOF', 'O_BINARY', 'PATH_MAX', 'MAX_PATH', '_MAX_PATH',
    'M_PI', 'FLT_MAX', 'DBL_MAX', 'S_ISDIR', 'S_ISREG', 'SIGPIPE',
    'INT_MAX', 'UINT_MAX', 'LONG_MAX', 'SIZE_MAX', 'errno', 'va_copy',
    'ENOENT', 'O_NOFOLLOW', 'O_CLOEXEC',
    # GTK, GLib, Pango, cairo, libzip, CMocka
    'GTK_CHECK_VERSION', 'GTK_MAJOR_VERSION', 'GTK_MINOR_VERSION',
    'GLIB_CHECK_VERSION', 'G_OS_WIN32', 'G_OS_UNIX', 'GDK_WINDOWING_X11',
    'GDK_WINDOWING_WAYLAND', 'GDK_WINDOWING_QUARTZ', 'GDK_WINDOWING_WIN32',
    'PANGO_VERSION_CHECK', 'CAIRO_HAS_PDF_SURFACE', 'CAIRO_HAS_SVG_SURFACE',
    'CAIRO_VERSION', 'CAIRO_VERSION_ENCODE', 'LIBZIP_VERSION_MAJOR',
    'ZIP_RDONLY', 'UNIT_TESTING',
    '__LP64__', '__ILP32__', '__ia64', '_M_IA64', '__powerpc64__',
    '__linux',
    # C library and system headers: locale.h, minwindef.h and sys/param.h
    'LC_MESSAGES', 'min',
    # Mini-XML (mxml.h)
    'MXML_MAJOR_VERSION',
    # gettext
    'ENABLE_NLS',
}

COND_RE = re.compile(r'^\s*#\s*(if|ifdef|ifndef|elif)\b(.*)$')
DEFINE_RE = re.compile(
    r'^\s*(?://\s*|/\*\s*)?#\s*(?:define|cmakedefine01|cmakedefine)\s+([A-Za-z_]\w*)')
IDENT_RE = re.compile(r'[A-Za-z_]\w*')
CMAKE_DEFS_RE = re.compile(
    r'^[ \t]*(add_compile_definitions|target_compile_definitions)\s*\(',
    re.M | re.I)
CMAKE_KEYWORDS = {'PRIVATE', 'PUBLIC', 'INTERFACE'}


def git_files():
    out = subprocess.run(['git', 'ls-files', '-z'], capture_output=True,
                         check=True).stdout.decode()
    return [f for f in out.split('\0') if f]


def read(path):
    with open(path, encoding='utf-8', errors='replace') as fh:
        return fh.read()


def logical_lines(text):
    """Yield (line number, line) with backslash-continued lines joined."""
    buf, start = '', 0
    for num, line in enumerate(text.split('\n'), 1):
        if not buf:
            start = num
        if line.endswith('\\'):
            buf += line[:-1] + ' '
            continue
        yield start, buf + line
        buf = ''
    if buf:
        yield start, buf


def strip_comments(expr):
    expr = re.sub(r'/\*.*?\*/', ' ', expr)
    return expr.split('//', 1)[0]


def cmake_args(text, start):
    """The arguments of the CMake call whose '(' ends at start."""
    depth, i, args, cur, quoted = 1, start, [], '', False
    while i < len(text) and depth:
        c = text[i]
        if c == '"':
            quoted = not quoted
        elif not quoted and c == '#':
            i = text.find('\n', i)
            i = len(text) if i < 0 else i
            continue
        elif not quoted and c == '(':
            depth += 1
        elif not quoted and c == ')':
            depth -= 1
            if not depth:
                break
        if not quoted and c.isspace():
            if cur:
                args.append(cur)
            cur = ''
        elif c != '"':
            cur += c
        i += 1
    if cur:
        args.append(cur)
    return args


def cmake_definitions(text):
    """Names a CMake file's compile definitions define."""
    names = []
    for m in CMAKE_DEFS_RE.finditer(text):
        args = cmake_args(text, m.end())
        if m.group(1).lower() == 'target_compile_definitions':
            args = args[1:]                 # the target
        for arg in args:
            if arg in CMAKE_KEYWORDS:
                continue
            if arg.startswith('$<'):
                # "$<cond:A;B>" defines A and B when cond holds
                arg = arg.rstrip('>').rsplit(':', 1)[-1]
            for item in arg.split(';'):
                m2 = re.match(r'(?:-D)?([A-Za-z_]\w*)', item)
                if m2:
                    names.append(m2.group(1))
    return names


def defined_symbols(files):
    """Every symbol the repository defines, and one place it does."""
    defined = {}
    for f in files:
        is_cmake = f.endswith('.cmake') or os.path.basename(f) == 'CMakeLists.txt'
        if not (is_cmake or f.endswith(('.c', '.h', '.cpp', '.in'))):
            continue
        try:
            text = read(f)
        except OSError:
            continue
        if is_cmake:
            for name in cmake_definitions(text):
                defined.setdefault(name, f)
            continue
        for num, line in logical_lines(text):
            m = DEFINE_RE.match(line)
            if m:
                defined.setdefault(m.group(1), f'{f}:{num}')
    return defined


def scan(f, text, defined, tested):
    """Problems in one file; records each symbol tested in tested."""
    problems = []
    for num, line in logical_lines(text):
        m = COND_RE.match(line)
        if not m:
            continue
        kind, expr = m.group(1), strip_comments(m.group(2)).strip()
        if kind in ('if', 'elif') and re.fullmatch(r'0+', expr):
            problems.append(f'{f}:{num}: #{kind} 0: code switched off'
                            ' for good; delete it')
            continue
        if kind in ('ifdef', 'ifndef'):
            names = IDENT_RE.findall(expr)[:1]
        else:
            # drop character constants and the defined operator
            expr = re.sub(r"'(\\.|[^'])'", ' ', expr)
            names = [n for n in IDENT_RE.findall(expr) if n != 'defined']
        for name in names:
            tested.setdefault(name, f'{f}:{num}')
            if (name in defined or name in EXTERNAL or name in SWITCHES
                    or (f, name) in PENDING):
                continue
            problems.append(f'{f}:{num}: #{kind} {name}: nothing defines'
                            f' {name}, so this branch never changes')
    return problems


def self_test():
    """The scanner on snippets with known answers: what it must catch,
    and what it must leave alone."""
    cmake = (
        'add_compile_definitions(\n'
        '\t"$<$<AND:${W},$<CONFIG:DEBUG>>:_DEBUG>"\n'
        '\t"$<${W}:WINDOWS;_CRT_X>"  # not COMMENTED\n)\n'
        '# add_definitions(-DHIDDEN)\n'
        'target_compile_definitions(tgt PRIVATE ONE TWO="${x}")\n')
    defs = set(cmake_definitions(cmake))
    failures = []
    if defs != {'_DEBUG', 'WINDOWS', '_CRT_X', 'ONE', 'TWO'}:
        failures.append(f'cmake_definitions gave {sorted(defs)}')
    defined = {n: 'cmake' for n in defs}
    for line in ('#define LOCAL 1', '// #define TURN_ON_ME',
                 '/* #define ALSO_ME */'):
        m = DEFINE_RE.match(line)
        if m:
            defined[m.group(1)] = 'c'
    caught = {
        '#if 0': '#if 0',
        '#if 0 // later': '#if 0',
        '#elif 0': '#elif 0',
        '#ifdef DEBUG': 'DEBUG',        # CMake only tests $<CONFIG:DEBUG>
        '#ifndef NOTHING': 'NOTHING',
        '#if defined(NOTHING) && WIN32': 'NOTHING',
        '#if HIDDEN': 'HIDDEN',          # its definition is commented out
        '#  ifdef TEST': 'TEST',
        '#if \\\n  FOO': 'FOO',
    }
    left_alone = [
        '#ifdef WIN32', '#if defined(_DEBUG) || WINDOWS', '#ifdef _CRT_X',
        '#ifdef ONE', '#if TWO', '#ifdef LOCAL', '#ifdef TURN_ON_ME',
        '#ifdef ALSO_ME', '#if 1', '#if LOCAL == 0', "#if 'a' == 97",
        '#ifdef MEMWATCH', '#if GTK_CHECK_VERSION(3,22,0)', '#else', '#endif',
        '#include "zero.h"', '// #ifdef NOTHING', 'x = 0; /* #if 0 */',
    ]
    for text, what in caught.items():
        found = scan('t.c', text, defined, {})
        if len(found) != 1 or what not in found[0]:
            failures.append(f'{text!r}: expected {what}, got {found}')
    for text in left_alone:
        found = scan('t.c', text, defined, {})
        if found:
            failures.append(f'{text!r}: expected nothing, got {found}')
    if scan('app/bin/fileio.c', '#ifdef LATER', defined, {}):
        failures.append('PENDING not honoured for fileio.c LATER')
    if not scan('app/bin/other.c', '#ifdef LATER', defined, {}):
        failures.append('PENDING for fileio.c applied to another file')
    for f in failures:
        print(f'self-test: {f}')
    print('self-test: ' + ('FAILED' if failures else 'OK'))
    return 1 if failures else 0


def main():
    if '--self-test' in sys.argv[1:]:
        return self_test()
    list_mode = '--list' in sys.argv[1:]
    files = git_files()
    defined = defined_symbols(files)
    ours = [f for f in files
            if SOURCE_RE.match(f) and not f.startswith(VENDORED)]

    problems, tested = [], {}
    for f in ours:
        problems += scan(f, read(f), defined, tested)

    if list_mode:
        for name in sorted(tested):
            where = (defined.get(name)
                     or ('external' if name in EXTERNAL else None)
                     or ('switch' if name in SWITCHES else None)
                     or ('pending #123' if any(n == name for _, n in PENDING)
                         else 'NOT DEFINED'))
            print(f'{name}\t{where}\t(tested at {tested[name]})')
        return 0
    if problems:
        for p in problems:
            print(f'::error::{p}' if os.environ.get('GITHUB_ACTIONS') else p)
        print(f'\n{len(problems)} problem(s). Delete code that is never '
              'compiled; turn a debug printf into a -d log category; if the '
              'symbol is defined outside the repository, add it to EXTERNAL '
              'in tools/check-preprocessor-switches.py with what defines it.')
        return 1
    print(f'OK: {len(tested)} symbols tested in {len(ours)} files, all defined.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
