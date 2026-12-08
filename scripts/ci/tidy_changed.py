"""Run clang-tidy on the .c files a change touches and fail on its changed lines.

Uses the repository's .clang-tidy and a compile_commands.json from a Ninja or
Makefile configure (CMakeLists.txt turns CMAKE_EXPORT_COMPILE_COMMANDS on).
Exits 1 if clang-tidy reports anything on a line added or changed since BASE
(see changed_warnings.py for how changed lines are found). Findings on other
lines of those files are counted and ignored: the legacy code has findings
nobody has triaged yet. A compiler error fails wherever it is.

Usage:
    cmake --preset linux          # or any Ninja configure
    python scripts/ci/tidy_changed.py -p build --base origin/main

Files named on the command line are checked in full, every line counting.
A changed .c file that isn't in compile_commands.json (it isn't built on this
platform, such as a Windows-only source on Linux) is listed and skipped.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
from scripts.ci.changed_warnings import (  # noqa: E402
    changed_lines, in_changed_lines, repo_relative, wanted_map)

# /abs/src/x.c:12:5: error: message [check-name,-warnings-as-errors]
DIAG_RE = re.compile(
    r"^(?P<path>.+?):(?P<line>\d+):(?P<col>\d+):\s*(?P<sev>warning|error):\s*(?P<msg>.*?)"
    r"(?:\s+\[(?P<checks>[^\]]+)\])?$")


def compiled_files(build_dir):
    """Repo-independent set of normalized absolute paths in compile_commands.json."""
    path = os.path.join(build_dir, "compile_commands.json")
    with open(path, encoding="utf-8") as f:
        entries = json.load(f)
    out = set()
    for e in entries:
        full = e["file"]
        if not os.path.isabs(full):
            full = os.path.join(e.get("directory", build_dir), full)
        out.add(os.path.normcase(os.path.normpath(full)))
    return out


def split_diagnostics(output):
    """Split clang-tidy output into (path, line, checks, text) blocks.

    A block is a warning or error line plus the source excerpt and notes that
    follow it, up to the next warning or error.
    """
    blocks, cur = [], None
    for raw in output.splitlines():
        m = DIAG_RE.match(raw)
        if m:
            cur = [m.group("path"), int(m.group("line")), m.group("checks") or "", [raw]]
            blocks.append(cur)
        elif cur is not None:
            cur[3].append(raw)
    return [(p, line, checks, "\n".join(text)) for p, line, checks, text in blocks]


def is_compiler_error(checks):
    # Unparsable code: report it wherever it is, since nothing else was checked.
    return checks == "" or "clang-diagnostic-error" in checks.split(",")


def select_diagnostics(blocks, changed, repo_root):
    """Split blocks into (on changed lines or compiler errors, count elsewhere)."""
    wanted = wanted_map(changed)
    kept, other, seen = [], 0, set()
    for path, line, checks, text in blocks:
        rel = repo_relative(path, repo_root, [repo_root])
        name = in_changed_lines(rel, line, wanted) if rel is not None else None
        if name is None and not is_compiler_error(checks):
            other += 1
            continue
        key = (rel or path, line, text.splitlines()[0])
        if key in seen:
            continue
        seen.add(key)
        kept.append(text)
    return kept, other


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-p", "--build-dir", default="build", help="directory holding compile_commands.json")
    ap.add_argument("--base", default="origin/main", help="branch or commit to compare against")
    ap.add_argument("--clang-tidy", default=os.environ.get("CLANG_TIDY", "clang-tidy"),
                    help="clang-tidy executable (default: $CLANG_TIDY or clang-tidy)")
    ap.add_argument("--repo", default=".", help="repository root (default: .)")
    ap.add_argument("files", nargs="*", help="check these files in full instead of the changed lines")
    args = ap.parse_args(argv)

    repo = os.path.abspath(args.repo)
    build_dir = os.path.join(repo, args.build_dir)
    tidy = shutil.which(args.clang_tidy) or args.clang_tidy
    if args.files:
        changed = {f.replace(os.sep, "/"): None for f in args.files}
    else:
        changed = {f: lines for f, lines in changed_lines(repo, args.base).items()
                   if f.endswith(".c") and lines != set()}
    if not changed:
        print("No changed lines in .c files.")
        return 0

    compiled = compiled_files(build_dir)
    to_check, skipped = [], []
    for rel in sorted(changed):
        full = os.path.normcase(os.path.normpath(os.path.join(repo, rel)))
        (to_check if full in compiled else skipped).append(rel)
    for rel in skipped:
        print("skipped (not in compile_commands.json): %s" % rel)
    if not to_check:
        return 0

    version = subprocess.run([tidy, "--version"], capture_output=True, text=True)
    print(version.stdout.strip().splitlines()[-1] if version.stdout else tidy)
    on_ci = os.environ.get("GITHUB_ACTIONS") == "true"
    failed, ignored = [], 0
    for rel in to_check:
        print("clang-tidy %s" % rel, flush=True)
        r = subprocess.run([tidy, "-p", build_dir, "--quiet", os.path.join(repo, rel)],
                           cwd=repo, capture_output=True, text=True, errors="replace")
        blocks = split_diagnostics(r.stdout)
        kept, other = select_diagnostics(blocks, {rel: changed[rel]}, repo)
        ignored += other
        if r.returncode != 0 and not blocks:
            # clang-tidy failed without a diagnostic (bad flags, crash): show why.
            kept.append(r.stderr.strip() or "clang-tidy exited with %d" % r.returncode)
        for text in kept:
            print(text)
            m = DIAG_RE.match(text.splitlines()[0])
            if on_ci and m:
                where = repo_relative(m.group("path"), repo, [repo]) or rel
                print("::error file=%s,line=%s::%s" % (where, m.group("line"),
                                                       m.group("msg").replace("%", "%25")))
        if kept:
            failed.append(rel)
    print("%d finding(s) on lines this change doesn't touch were ignored." % ignored)
    if failed:
        print("clang-tidy found problems on changed lines in: %s" % ", ".join(failed))
        print("See CODING_STANDARDS.md, Static analysis. Fix the code, or if a check is wrong "
              "for one line, add // NOLINT(check-name) with the reason.")
        return 1
    print("clang-tidy is clean on the changed lines of %d file(s)." % len(to_check))
    return 0


if __name__ == "__main__":
    sys.exit(main())
