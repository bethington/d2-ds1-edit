"""Run clang-tidy on the .c files a change touches.

Uses the repository's .clang-tidy and a compile_commands.json from a Ninja or
Makefile configure (CMakeLists.txt turns CMAKE_EXPORT_COMPILE_COMMANDS on).
Exits 1 if clang-tidy reports anything in those files.

Usage:
    cmake --preset linux          # or any Ninja configure
    python scripts/ci/tidy_changed.py -p build --base origin/main

A changed .c file that isn't in compile_commands.json (it isn't built on this
platform, such as a Windows-only source on Linux) is listed and skipped.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
from scripts.ci.changed_warnings import changed_files  # noqa: E402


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


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-p", "--build-dir", default="build", help="directory holding compile_commands.json")
    ap.add_argument("--base", default="origin/main", help="branch or commit to compare against")
    ap.add_argument("--clang-tidy", default=os.environ.get("CLANG_TIDY", "clang-tidy"),
                    help="clang-tidy executable (default: $CLANG_TIDY or clang-tidy)")
    ap.add_argument("--repo", default=".", help="repository root (default: .)")
    ap.add_argument("files", nargs="*", help="check these files instead of the changed ones")
    args = ap.parse_args(argv)

    repo = os.path.abspath(args.repo)
    build_dir = os.path.join(repo, args.build_dir)
    tidy = shutil.which(args.clang_tidy) or args.clang_tidy
    files = args.files or [f for f in changed_files(repo, args.base) if f.endswith(".c")]
    if not files:
        print("No changed .c files.")
        return 0

    compiled = compiled_files(build_dir)
    to_check, skipped = [], []
    for rel in files:
        full = os.path.normcase(os.path.normpath(os.path.join(repo, rel)))
        (to_check if full in compiled else skipped).append(rel)
    for rel in skipped:
        print("skipped (not in compile_commands.json): %s" % rel)
    if not to_check:
        return 0

    version = subprocess.run([tidy, "--version"], capture_output=True, text=True)
    print(version.stdout.strip().splitlines()[-1] if version.stdout else tidy)
    failed = []
    for rel in to_check:
        print("clang-tidy %s" % rel, flush=True)
        r = subprocess.run([tidy, "-p", build_dir, "--quiet", os.path.join(repo, rel)], cwd=repo)
        if r.returncode != 0:
            failed.append(rel)
    if failed:
        print("clang-tidy found problems in: %s" % ", ".join(failed))
        print("See CODING_STANDARDS.md, Static analysis. Fix the code, or if a check is wrong "
              "for one line, add // NOLINT(check-name) with the reason.")
        return 1
    print("clang-tidy is clean on %d file(s)." % len(to_check))
    return 0


if __name__ == "__main__":
    sys.exit(main())
