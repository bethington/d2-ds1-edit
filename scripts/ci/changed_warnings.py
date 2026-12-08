"""Fail on compiler warnings on the lines a change touches.

The build turns on -Wall -Wextra -Wshadow (GCC, Clang) and /W4 (MSVC). Code
inherited from win_ds1edit still produces many of those warnings, so CI cannot
fail on every one. This reads a build log, keeps the warnings reported on
lines added or changed since BASE, and exits 1 if there are any.

Usage:
    cmake --build --preset ci-release 2>&1 | tee build.log
    python scripts/ci/changed_warnings.py --log build.log --base origin/main

Changed lines come from `git diff -U0 -w` between the merge base of BASE and
HEAD and the working tree, plus every line of an untracked file, so it also
works on uncommitted local edits. -w leaves out lines whose only change is
whitespace, so re-indenting old code doesn't make its warnings yours. A
warning that a change causes on a line it didn't touch (a variable left
unused by a deleted line, say) isn't caught; review still should. Only warnings from files the build compiled appear in
the log, so build from clean (or with --clean-first) before checking.
"""

import argparse
import os
import re
import subprocess
import sys

# path:line:col: warning: message [-Wflag]          (GCC, Clang)
GCC_RE = re.compile(r"^(?P<path>.+?):(?P<line>\d+):(?:\d+:)?\s*warning:\s*(?P<msg>.*)$")
# path(line): warning C4100: message                 (MSVC, cl via Ninja)
# path(line,col): warning C4100: message [x.vcxproj] (MSVC, MSBuild)
MSVC_RE = re.compile(
    r"^(?P<path>.+?)\((?P<line>\d+)(?:,\d+)?\)\s*:\s*warning\s+(?P<code>C\d+)\s*:\s*(?P<msg>.*?)"
    r"(?:\s+\[[^\]]*\.vcxproj\])?$"
)
# Ninja's progress prefix, e.g. "[12/80] " (a warning line never has one, but
# a line can be glued to it when output is interleaved).
NINJA_PREFIX_RE = re.compile(r"^\[\d+/\d+\]\s+")
# @@ -12,3 +14,5 @@  (the new side's first line and line count)
HUNK_RE = re.compile(r"^@@ -\d+(?:,\d+)? \+(?P<start>\d+)(?:,(?P<count>\d+))? @@")


def parse_warnings(lines):
    """Yield (path, line, message) for each warning line in a build log."""
    for raw in lines:
        text = NINJA_PREFIX_RE.sub("", raw.rstrip("\r\n").strip())
        m = MSVC_RE.match(text)
        if m:
            yield m.group("path"), int(m.group("line")), "%s: %s" % (m.group("code"), m.group("msg"))
            continue
        m = GCC_RE.match(text)
        if m:
            yield m.group("path"), int(m.group("line")), m.group("msg")


def repo_relative(path, repo_root, search_dirs):
    """Map a path from the log to a repo-relative, forward-slash path, or None."""
    candidates = [path] if os.path.isabs(path) else [os.path.join(d, path) for d in search_dirs]
    root = os.path.normcase(os.path.normpath(os.path.abspath(repo_root)))
    for cand in candidates:
        full = os.path.normcase(os.path.normpath(os.path.abspath(cand)))
        if full == root or not full.startswith(root + os.sep):
            continue
        rel = os.path.relpath(full, root).replace(os.sep, "/")
        if os.path.isabs(path) or os.path.exists(cand):
            return rel
    return None


def normalize_key(rel):
    # Windows paths are case-insensitive and MSVC may print them in any case.
    return rel.lower()


def git_lines(repo_root, *args):
    out = subprocess.run(["git", "-C", repo_root, *args], capture_output=True, text=True,
                         encoding="utf-8", errors="replace", check=True)
    return [l for l in out.stdout.splitlines() if l]


def changed_files(repo_root, base):
    merge_base = git_lines(repo_root, "merge-base", base, "HEAD")[0]
    files = git_lines(repo_root, "diff", "--name-only", "--diff-filter=d", merge_base)
    files += git_lines(repo_root, "ls-files", "--others", "--exclude-standard")
    return sorted(set(files))


def parse_diff_lines(diff):
    """Map each file in `git diff -U0` output to the set of its new-side line numbers.

    A file whose hunks only delete lines maps to an empty set; a deleted file
    is left out.
    """
    out, cur = {}, None
    for text in diff:
        if text.startswith("+++ "):
            path = text[4:].rstrip("\r\n")
            cur = path[2:] if path.startswith("b/") else None  # "+++ /dev/null": deleted
            if cur is not None:
                out.setdefault(cur, set())
            continue
        if cur is None:
            continue
        m = HUNK_RE.match(text)
        if m:
            start = int(m.group("start"))
            count = 1 if m.group("count") is None else int(m.group("count"))
            out[cur].update(range(start, start + count))
    return out


def changed_lines(repo_root, base):
    """Map changed files to their added or changed lines; None means every line."""
    merge_base = git_lines(repo_root, "merge-base", base, "HEAD")[0]
    diff = git_lines(repo_root, "-c", "core.quotePath=false", "diff", "-U0", "-w",
                     "--no-color", "--no-ext-diff", merge_base)
    lines = parse_diff_lines(diff)
    for f in git_lines(repo_root, "ls-files", "--others", "--exclude-standard"):
        lines[f] = None
    return lines


def in_changed_lines(rel, line, wanted):
    """wanted maps normalize_key(file) -> (git name, line set or None)."""
    entry = wanted.get(normalize_key(rel))
    if entry is None:
        return None
    name, lines = entry
    return name if lines is None or line in lines else None


def wanted_map(changed):
    """Accept {file: lines-or-None} or a plain list of files (every line)."""
    if not isinstance(changed, dict):
        changed = {f: None for f in changed}
    return {normalize_key(f): (f, lines) for f, lines in changed.items()}


def select_warnings(warnings, changed, repo_root, search_dirs):
    """Split warnings into (on changed lines, count elsewhere), deduplicated.

    changed maps a repo-relative file to its changed line numbers (None for
    every line), or is a list of files whose every line counts.
    """
    # Report each hit under the file's name as git spells it: MSVC can print
    # a path in lower case, and annotations need the real name.
    wanted = wanted_map(changed)
    hits, seen, other = [], set(), 0
    for path, line, msg in warnings:
        rel = repo_relative(path, repo_root, search_dirs)
        name = in_changed_lines(rel, line, wanted) if rel is not None else None
        if name is None:
            other += 1
            continue
        key = (normalize_key(rel), line, msg)
        if key in seen:
            continue  # a header's warning repeats once per file that includes it
        seen.add(key)
        hits.append((name, line, msg))
    return hits, other


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--log", required=True, help="build log to read ('-' for stdin)")
    ap.add_argument("--base", default="origin/main", help="branch or commit to compare against")
    ap.add_argument("--build-dir", default="build",
                    help="directory relative paths in the log are relative to (default: build)")
    ap.add_argument("--repo", default=".", help="repository root (default: .)")
    args = ap.parse_args(argv)

    repo_root = os.path.abspath(args.repo)
    search_dirs = [os.path.join(repo_root, args.build_dir), repo_root]
    changed = changed_lines(repo_root, args.base)
    if args.log == "-":
        lines = sys.stdin.readlines()
    else:
        with open(args.log, encoding="utf-8", errors="replace") as f:
            lines = f.readlines()

    hits, other = select_warnings(parse_warnings(lines), changed, repo_root, search_dirs)
    on_ci = os.environ.get("GITHUB_ACTIONS") == "true"
    for rel, line, msg in hits:
        if on_ci:
            print("::error file=%s,line=%d::%s" % (rel, line, msg.replace("%", "%25")))
        print("%s:%d: warning: %s" % (rel, line, msg))
    print("%d warning(s) on lines changed in %d file(s); %d warning line(s) on lines this "
          "change doesn't touch were ignored." % (len(hits), len(changed), other))
    if hits:
        print("A new warning is a bug (CODING_STANDARDS.md, Language and portability, rule 5). "
              "Fix every warning on the lines you changed.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
