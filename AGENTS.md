# AGENTS.md

## What this is

DS1Edit is a level editor for Diablo II (`.ds1` map files), written in C99 with
Allegro 5 and GPU-accelerated rendering. It is a continuation of Paul Siramy's
`win_ds1edit`, ported from Allegro 4. It builds for Windows (x86), Linux (x86_64) and
macOS (arm64), reads tiles, sprites and tables straight from the user's own Diablo II
MPQ archives, and ships no game assets. Licence and file-by-file attribution: `LICENSE`
and `NOTICE`.

## Layout

- `src/`: C sources. `core/` (DS1, DT1, COF, DCC, DC6, palette, text tables), `render/`
  (the preview pipeline), `editor/` (tiles, objects, paths, undo), `ui/` (event loop,
  dialogs, windows), `cli/` (headless verbs), `mpq/` (archive reader). Platform code is
  in `platform.c`, `mac_platform.c` and the `mac_*.m` files.
- `assets/`: area INI presets, editor data (`assets/editor/`) and interface images
  (`assets/ui/`), copied next to the executable at build time.
- `test/`: Unity C suites (`test_*.c`), Python suites (`test/python/`), fuzz harnesses
  (`test/fuzz/`), golden screenshots (`test/golden/`), equivalence contracts
  (`test/equivalence/`).
- `scripts/`: golden runner, equivalence and qualification tools, CI helpers, perf tools.
- `release/`: release qualification records and their README.
- `docs/`: user guides, format references, `docs/preservation/` (archived community
  documentation), the testing ledger, design plans. Full file tree: `docs/structure.md`.

## Build, test, run

Presets are in `CMakePresets.json`; prerequisites, vcpkg setup and the test tiers are in
`BUILDING.md`.

```bash
cmake --preset default && cmake --build --preset dev     # Windows VS2022 x86 (not run: needs vcpkg and Visual Studio)
cmake --preset linux && cmake --build --preset linux     # Linux, Ninja + system Allegro 5 (not run: Windows host)
cmake --preset macos && cmake --build --preset macos     # macOS, Ninja + Homebrew Allegro 5 (not run: Windows host)
ctest --preset fast                                      # portable unit suites (not run: needs a build)
ctest --preset check                                     # before pushing (not run: needs a build)
python -m unittest discover -s test/python -t . -p "test_*.py"  # Python suites (not run to completion: still running at 150 s on 2026-12-18, one failure seen before the cutoff)
python scripts/run_golden_tests.py --core --tolerance 4  # golden screenshots (not run: needs a vanilla 1.13c runtime)
ds1edit <file.ds1> <ID> <DEF> --headless out.png         # headless render (not run: needs a build and game data)
```

- Python dependencies: `pip install -r test/python/requirements.txt` (Pillow).
- Run tiers: `fast` while working, `check` before pushing, `full` for releases
  (`BUILDING.md`, "Test tiers: which preset when"). Tests that open the editor set
  `DS1EDIT_TEST_OFFSCREEN=1`.
- Tests that need a licensed Diablo II install, Project Diablo 2 or a live game are local
  lanes and never run in public CI.
- PR checks (format, warnings, clang-tidy) cover only changed lines:
  `BUILDING.md`, "Checks before a pull request".

## Rules

- Read `CODING_STANDARDS.md` before writing or reviewing C code. Key points: C99 that builds
  on GCC, Clang and MSVC for 32-bit Windows and 64-bit Linux and macOS; fixed-width types
  for file-format values; new platform code behind `platform.h`; no new warnings;
  `git clang-format origin/main` before committing.
- Treat every game file as hostile input: bounds-checked reads, count checks that cannot
  overflow, a test for each new parser path with a truncated or oversized input
  (`CODING_STANDARDS.md`, "Reading game files").
- A bug fix comes with a test that fails without the fix. Run anything that opens a window
  in windowed mode, never fullscreen.
- A commit subject is one plain imperative sentence; the body says why.
- Code derived from `win_ds1edit` keeps its attribution header pointing to `NOTICE`.
- Releases ship on all three platforms together; a change that builds on only one is not
  done.
- Issues live in GitHub Issues and are handled with the `gh` CLI; triage labels and domain
  docs are described in `docs/agents/agent-skills.md`.

## Where to read more

- `README.md`: install, configuration, controls, troubleshooting.
- `BUILDING.md`: prerequisites, presets, test tiers, fuzzing, release gate, packages.
- `CODING_STANDARDS.md`: the coding rules above in full.
- `docs/structure.md`: directory layout.
- `docs/README.md` and `docs/BOOK-STATUS.md`: the book-style guides, references and
  tutorials, with `docs/book-conventions.md`.
- `docs/preservation/`: archived community documentation, kept as published.
- `docs/release-readiness.md`, `docs/testing/` and `release/qualification/README.md`: release
  evidence and the qualification gate.
- `docs/plans/` and `docs/superpowers/`: design plans and specs; they stay the source of
  truth for those designs.
- `docs/agents/agent-skills.md`: issue tracker, triage labels and domain docs for agent skills
  (`docs/agents/issue-tracker.md`, `triage-labels.md`, `domain.md`).

## Status and roadmap

Status and roadmap: `projects/d2-ds1-edit.md` in Ben's private atlas repo.

When you finish meaningful work here, update that atlas page: Now, Done, Next, and its
`Last reviewed` date. (For Ben's agents only; contributors can ignore this.)
