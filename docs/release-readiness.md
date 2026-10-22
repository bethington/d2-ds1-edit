# Release readiness review

Review started 2026-10-21 against the current working tree, including its
pre-existing staged, unstaged, and untracked changes. This is an initial
release-risk assessment, not a claim that every source line has been reviewed.
No release has been published and no version has been changed.

## Current verdict

**Hold release.** The isolated `release/113c-testing` worktree passes 48 of 49
CTest suites on both Windows x86 and Ubuntu x86_64, including recorded
original-game palette replay and authored decoder replay. The
failing suite records incomplete legacy save support: version 2/3 writes are
now safely blocked to prevent demonstrated tag-layer loss. The runner's two
reproduced false-success paths are fixed and covered by regression tests.
Five of six existing core screenshots remain unexplained mismatches. Map/edit/
save integrity, the remaining reference contracts, and native distribution
qualification still require the approved work packages.

Package C now exercises the real DS1 reader with 19 authored complete snapshots
across versions 2–18 and ten native tests. Eight malformed required-prefix
checks failed before the reader fix and pass afterward. This validates required
header/string/layer/object boundaries, not all optional tails. The latest local
run passed 196 Python tests on both platforms; source-line coverage remains
unmeasured. Eighteen save-recovery/protection tests and twelve real editing/undo
tests pass locally. Canonical save comparisons preserve 17/19 authored cases;
the other two are safe rejections, reported separately with `required_ready=false`.
On 2026-10-22 the maintainer approved blocking affected legacy writes until
conversion is verified. Manual saves, rolling TMP files and project redirection
are rejected before I/O or editor-state changes. Explicit Quit remains available
without an autosave; no save-success message appears for a rejection. Native GUI
confirmation of that modal flow remains pending. C2/C3 implementation has local
Windows verification; original-game loader validation and remaining
native platform qualification are still required. At the last loader-analysis
attempt there was no running Ghidra instance and port 8089 refused connections.
The bridge became available during D2; original decoder decompilation and
assembly can now be read. Native invocation and output recipes are still unverified.

The real-reader corpus sweep now parses all 2,276 identified DS1 paths (2,261
distinct payloads), including the original version-3 `court1b.ds1`. Overall
2,264 cases pass and 12 remain unavailable because their declared `debris.dt1`
dependency is unresolved. Missing patch enumeration also remains visible.
The run returns 1 with `required_ready=false`; it checks reader/schema and
dependency identities, not TXT joins, rendering or game equivalence. Both
declared original-loader discovery cases are unavailable. REA identified the
original module, but no complete function/ABI/state/output recipe was obtained.
See [DS1 evidence and reproduction](../test/equivalence/ds1-corpus.md).

Installation/resource/project tests now reproduce and fix unsafe project
prefix/capacity handling and a TXT use-after-free after a moving `realloc`.
Six installation and nine real resolver/TXT cases pass. The latter also pass
MSVC x86 AddressSanitizer with a deterministic moving-buffer regression.
The first [native resource profile](../test/equivalence/resource-corpus.md)
now reports 40 byte/owner matches, no mismatches and one unavailable case: the
absent patch listfile. `MonStats2.txt` was found by name and included in a
separate expanded baseline with 29,689 known resources. All earlier resources'
identities remain unchanged. Patch enumeration and `debris.dt1` remain unresolved.

D1 authored value checks now cover all 64×256 tile keys with independent
flag-bit variations (933,888 associations across wall/floor/shadow), all 25
legacy orientation inputs through the real reader, four actual AnimData
load/lookup cases and five additional palette cases. A regression exposed the
documented `.cof` suffix failing AnimData lookup; the bounded query fix passes.
Shared-comparator controls detect a seven-bit tile mask, identity orientation
table, wrong AnimData record stride and case-sensitive hash. These are authored
checks; original PL2 channel interpretation and original AnimData/decoder
observations remain unavailable. D1 is not fully qualified.

D2 now has eight real DC6 cases covering indexed pixels, signed origins,
direction/frame ordering, short rows, required-prefix truncations, invalid
offsets/runs, clipped bitmap writes and explicit literal-versus-skip masks.
They pass native Windows and MSVC x86 AddressSanitizer. A reproduced animation
loader bug accepted an over-wide run and cached partial output; it now uses the
checked raw parser and publishes only a complete direction. DCC/DT1 raw output,
composition/export integration and independent original decoder observations
are still being qualified. DC6 source flip flags are preserved; their game effect is
unverified and no new flip interpretation has been invented.

Nineteen DCC cases now pass on Windows and Ubuntu x86_64, with Linux ASan/UBSan.
They reproduced invalid signed shifts, a negative
offset lost by four-byte writes into an eight-byte Linux `long`, and unsafe
header counts/offsets. The shared parser fixes are verified on both platforms.
Raw capture now observes real pixel writes and cell reuse before palette
conversion. Six DT1 loader cases pass, including a symbolized subtile-offset
crash regression fixed by validating geometry and payloads before drawing.
Six source-bound authored DC6/DCC/DT1 replay cases pass on each platform.
The full Linux Release build and CTest run use an SDK extracted only inside
the worktree. That run also reproduced and fixed accepting a directory as an
archive and two incompatible output-pointer declarations accepted by MSVC.
It does not establish Linux GUI or distribution readiness; macOS remains untested.

An identified eight-resource decoder smoke run decoded seven resources. An
older-format `barracks.dt1` was rejected; its use by the 1.13c game remains
unestablished. Recovered original DCC routines consume hidden EAX/ESI inputs,
and the direction routine requires allocator/critical-section state. No original
decoder output comparison has been captured. See [decoder evidence](../test/equivalence/decoder-cases.md).

D3 adds six actual composition cases, a duplicate-component regression, five
progress-state cases and APNG write/close failure tests. Ten generated PNG/APNG
files (twelve frames) are independently checked by Pillow for pixels, alpha,
dimensions, order and timing, including both DC6 directions and DCC delta reuse.
An actual native underfilled animation must fail and its file must be rejected.
The checks reproduced and fixed malformed components reporting success,
undeclared COF components being fetched, duplicate empty-class metadata loss,
LP64 PNG size errors, bare output-name loss, partial PNG exports reporting
success, APNG close losing an earlier error and progress arithmetic overflow.
Linux ASan/UBSan passes the exercised composition, progress, APNG and PNG paths;
the optional live DCC CLI case remains explicitly ignored without its configured
game asset. Original composition/blend observations, DT1 PNG coverage, native
UI cancellation and macOS qualification remain open. See
[export evidence and scope](../test/equivalence/export-cases.md).

D4 now binds six-map renders to identified vanilla inputs, owned INI/assets,
isolated preferences and source/compiler/executable identity. Each Windows map
produces identical repeat pixels. At exact tolerance zero, the cave matches and
five maps differ; authored decoder, composition and export replays all pass.
A native Ubuntu run also repeats identically and passes those authored feature
groups, but differs from all six historical references. Cross-platform initial
object state is not yet captured. A harness gamma spelling error was reproduced and fixed, and its earlier
outputs retained as invalid evidence. The driver checks the editor's reported
gamma before comparison. Historical reference input/state bindings and native
intermediate render stages remain missing, so these results do not resolve the
five discrepancies or qualify D4. No reference/tolerance update was made. See
[visual diagnosis and commands](../test/equivalence/render-cases.md).

## Implementation progress

Package A adds 28 authored runner tests, strict process/image checks, complete
selected-suite accounting, persistent diagnostic artifacts, and atomic explicit
reference updates. All three platform CI jobs install its dependencies and
require its CTest registration. Linux/macOS jobs have been configured, not
executed in this local session.

Package B's first live pilot compares the real production palette lookup with
original 1.13c D2CMP over 284 distinct authored inputs: all agree. A constant
result fails 281 cases; swapped query channels fail 235. A second fresh original
capture also agrees. Portable replay records the compiled source/compiler and
executable identity and needs no game install. These are finite nearest-colour
results; they do not validate PL2 decoding or full screenshots.

The corpus builder hashes explicit original binaries/archives and effective
resources through the corrected MPQ reader. The initial scan catalogued 2,276
DS1 files. The final manifest hashes 29,688 effective resources and reports no
DS1-header metadata errors. Its digest is
`551d6e76f545a48d7166809effe38a6ac583d33bcbfdd97a570874be666f6aca`.
The patch archive has no listfile, and
`data\global\tiles\expansion\siege\debris.dt1` remains unresolved. These limits
block corpus qualification; the generator returned 1 rather than a false pass.
See the [behavior ledger](testing/behavior-ledger.md) and
[pilot evidence](../test/equivalence/palette-pilot.md).

## Verification performed

| Check | Result | Local evidence (gitignored) |
| --- | --- | --- |
| Configure Windows VS 2022 x86 | Pass with installed dependencies | `tmp/build-vs2022/` |
| Build Release, parallelism 4 | Pass | `tmp/release-baseline-build.log` |
| CTest after Release build, timeout 120 seconds | 29/29 suites passed, 102.30 seconds | `tmp/release-verified-tests.log` |
| Initial sandboxed CTest invocation | 28 passed; project suite timed out at 90 seconds | `tmp/release-baseline-tests.log` |
| Core golden comparisons, tolerance 4, zoom 1:4 | 1 passed, 5 failed, 0 skipped | `tmp/release-baseline-golden.log` |
| CPack ZIP | Pass; 122 entries, eight DLLs, license and notices present | `tmp/release-baseline-package.log`, `tmp/release-review-packages/` |
| ZIP game-data exclusion inspection | No `tiles/`, `excel/`, checked palette/cache files, or MPQs detected | ZIP inspection during review |
| Extracted ZIP `help` | Exit 0; expected CLI verbs present | `tmp/release-package-smoke/` |
| Act 1 GUI `--selftest=30` | Exit 0; OpenGL initialized on NVIDIA renderer | `tmp/release-gui-smoke.log` |

The first CTest invocation overlapped the build and is not the authoritative
post-build result. The subsequent complete run above is the baseline. The
project timeout did not recur outside the sandbox; its cause is not established.

The build tools were not on the shell PATH. CMake/CTest/CPack were run from
CLion's bundled CMake directory. MSBuild required execution outside the sandbox
to read Windows SDK metadata. The uv Python shim points to a missing interpreter;
the installed Microsoft Store Python 3.13 interpreter with Pillow 12.3 was used
directly. These are local environment issues, not demonstrated product defects.

### Golden screenshot results

| Map | Result | Differing pixels | Maximum channel difference |
| --- | --- | --- | --- |
| act1_town | Fail | 147,096 / 1,920,800 (7.66%) | 93 |
| act1_cave | Pass | 0 / 290,000 | 0 |
| act2_desert | Fail | 5,615 / 858,000 (0.65%) | 135 |
| act3_jungle | Fail | 133,464 / 879,120 (15.18%) | 68 |
| act4_fortress | Fail | 5,238 / 382,800 (1.37%) | 90 |
| act5_town | Fail | 132,110 / 1,344,800 (9.82%) | 159 |

No golden references were updated. These failures establish a mismatch, not its
cause. Rendering regressions, different game-data versions, configuration, and
animation nondeterminism must be distinguished before changing references or
tolerance.

## Findings

### Resolved in package A: screenshot checks reported false success

At the audit baseline, `scripts/run_golden_tests.py` returned zero whenever `failed == 0`, even if every
selected map was skipped. An isolated invocation with a missing fixture printed
`0 passed, 0 failed, 1 skipped` and returned zero.

At that baseline, `render_headless()` ignored the renderer's process status and accepted any
nonempty output file. With a mocked renderer returning exit 1 and an existing
nonempty output file, it returned `True`. That implementation deliberately
tolerated teardown failures and was unsuitable as a strict release gate.

Package A added regression tests for missing references and INIs, empty map selection,
nonzero renderer exits, timeouts, and absent/invalid output. It defines strict
release behavior explicitly and preserves diagnostic output on failure.

### High: map saving and remaining reader boundaries need integrity tests

New CTest targets link the real `src/core/ds1.c` and check complete authored
snapshots. The reader now validates the required prefix before header access,
filename traversal, layer allocation, or object growth, and checks disk reads.
Eight controlled malformed-prefix tests reproduced false acceptance before
this fix. Optional groups/paths, legacy orientations, resize and path-capacity
boundaries still need additional tests; no complete parser-safety claim is made.

The original writer ignored writes and close failures and changed a redirected
map name before success. Controlled faults reproduced those failures. The new
checked writer validates all writes and close on an exclusively created sibling
stage, preserves numbered backups starting at 000, rolls back failed publication,
and changes map name/save count only after success. Sixteen fault/policy tests
pass, including a failed rollback reporting the recoverable backup path. Project
directory creation now rejects regular-file parents and propagates failure.

An independent Python file parser and real reader compare every canonical field
of each saved authored fixture. Seventeen pass. After two RED protection tests,
version 2/3 saves are blocked to prevent the demonstrated tag loss. Safe rejection
requires the declared probe outcome, unchanged source bytes and no output file;
ordinary errors or unexpected acceptance cannot count as expected rejection.
The strict preservation gate remains incomplete and returns nonzero.
The snapshot does not represent unused high orientation bytes or the reserved
pre-group dword, so these tests cannot establish their preservation or meaning.

### Partly resolved: real undo and object/path editing now have direct tests

New targets link actual tiles, disk-backed undo, objects, paths, input and palette
code. Five tile cases check complete property/selection/block-index restoration,
two undo steps, no-op boundaries, hidden layers, row segments and separate maps.
Seven object/path cases check create/copy/delete/move, attached paths, object undo,
path replacement/append/stop/cancel/commit, capacity and map bounds, and real
save/reload. Two RED tests reproduced empty deletion creating an object and
negative path coordinates being accepted; narrow guards fix both. Memory bitmap
drawing is real; asset/modal windows, native resizing and animation reload are
explicitly unavailable hooks. Native GUI/input qualification remains required.

### Medium: CI does not validate extracted packages or display startup

The build workflow runs CTest on three operating systems. The release workflow
also runs CTest before CPack, but performs no extracted-package smoke test.
Neither workflow runs golden screenshots or the display-creating `--selftest`.

The Windows ZIP inspection passed on this developer machine. A clean-machine
test remains necessary: the executable uses the dynamic MSVC runtime, while
the package's eight DLLs do not include VCRUNTIME140 and dependency collection
excludes System32. Startup on this host cannot prove the package needs no
redistributable on another host.

Add archive-content assertions, extracted executable CLI tests, paths containing
spaces, and runtime-dependency checks. Use synthetic fixtures in public CI and
keep tests requiring a licensed game installation in an explicit local lane.

### Medium: macOS bundle build and packaging differ

The build assembles `bin/ds1edit.app`, but CPack install rules install only the
plain executable and assets. The bundle provides the identity used by the
project's Input Monitoring integration. Decide whether the released package
must include this entry point and verify that artifact on macOS.

`cmake/macos/Info.plist.in` substitutes `@DS1EDIT_VERSION_STR@`, but the root
CMake file only defines that name as a C preprocessor definition, not a CMake
variable. With the current defaults the configured bundle version is empty.
This is a source-review finding; a native macOS build was not run here.

### Medium: test and build instructions are stale

README now lists the new gates and links this assessment.
BUILDING advertises CMake 3.20 while the project
requires 3.21. Its dev-build example then runs a Release-only test preset.
Some runtime-data guidance still describes the pre-MPQ workflow and `data/`.

Update these instructions after the test commands and release gates settle.

## Testing completeness

The initial audit inventory contained 84 production C files, 30 `test_*.c` files (one was a
stub helper), and 249 `RUN_TEST` registrations across 29 CTest suites. This is
an inventory, **not a line or branch coverage percentage**. No instrumented
coverage measurement has been performed.

| Area | Current evidence | Significant gap |
| --- | --- | --- |
| Compose/export helpers | Many Unity suites, APNG structure checks | Real decoder/MPQ integration and exported pixel validation |
| Palette/cache/DT1 pixels | Focused unit suites | Full DT1 loader and malformed file coverage |
| Selection and input edges | Real tile/object undo, path UI commands with memory bitmaps, selection integration | Native GUI events, asset/modal integration |
| Project/preferences | File round-trip and paths; checked copy-on-save and parent failures | Full resource/path-capacity integration |
| CLI | Five smoke cases | Data-independent validation of more verbs and quoted paths |
| DS1 persistence | Real reader: 19 canonical snapshots; 16 save-fault/protection tests; 17 preserved saves, two safe legacy rejections | Verified v2/v3 writing, optional-tail corruption, corpus/game comparisons |
| Rendering | 42 stored PNG references; six core comparisons run locally | Five current core mismatches; determinism and CI integration |
| Packaging | CPack jobs; local ZIP generated and inspected | Clean-machine runtime closure, extracted-package startup, native macOS artifact |

## Release exit criteria to implement

1. Reconcile the five core golden mismatches with recorded evidence; do not
   silently regenerate references or raise tolerance.
2. Add regression tests for the reproduced screenshot-runner false successes.
3. Establish DS1 save/load and actual undo regression suites, plus prioritized
   malformed-input and write-failure cases. Fix defects those tests demonstrate.
4. Add automated package-content and extracted-startup checks and version
   consistency checks before release artifacts can reach the publish job.
5. Record native Linux and macOS build/test/package results for this revision
   if the release retains all three advertised platform targets.
6. Record a successful local GUI selftest and a short manual edit/save/reopen/
   undo checklist against a licensed installation. Unit and screenshot checks
   alone cannot establish usable display and input behavior.
7. Report instrumented coverage with exclusions and explicit untested areas;
   use covered release-critical behavior as the criterion, not an invented
   percentage inferred from suite counts.

The maintainer confirmed vanilla Diablo II 1.13c as the current compatibility
target. Other game versions and mod distributions are outside the initial
equivalence baseline. Historical DS1 file-format versions present in the
vanilla 1.13c archives remain part of this target.

Reference comparisons must identify the original 1.13c binaries and input
archives by hash; the mixed local `assets/tiles/` tree is not a vanilla reference
corpus. The editor's advertised Windows, Linux, and macOS platforms are a
separate dimension from the supported game version.

The maintainer also selected recorded reference results for everyday CI plus
live original-game comparisons before releases. The full proposed behavior
matrix, evidence contracts, work packages, and release qualification criteria
are in the [vanilla 1.13c testing design](superpowers/specs/2026-10-21-vanilla-113c-testing-design.md).
The complete design passed an independent builder review and was approved by
the maintainer on 2026-10-21, including the three-platform scope and core release
qualification profile. The [implementation roadmap and six package plans](superpowers/plans/2026-10-21-vanilla-113c-testing.md)
are being executed in the isolated worktree. A/B and C1/C2/C3 are recorded complete
under the approved legacy-save guard. C4 has a complete reader sweep but remains
blocked on original-loader evidence. C5 authored checks pass and its resource
profile is executed; complete enumeration remains unqualified. D1 authored
visual-value checks pass; remaining original observations and D2–F are pending.
The remaining packages and native platform evidence
are still required. No release was published.
