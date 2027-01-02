# Reviewed qualification records

This directory holds one file per qualified release candidate:
`release/qualification/<source_state_digest>.json`. Each is a
`ds1edit.qualification/1` report with `ready: true`, written by
`python -m scripts.equivalence.release_record` (or `qualify`) and committed
only after a maintainer reviews it. `.github/workflows/release.yml` refuses to
publish without one.

Nothing in this directory is part of the source state it describes:
`source_state_digest()` excludes `release/qualification/`, so the record can
arrive in a metadata-only follow-up commit and the tag can point at that commit.

## Cutting a release, end to end

1. **Candidate.** Merge to `main` (or push the release commit) and let
   `build.yml` finish green. Each platform job uploads `candidate-<platform>`
   (package, manifest, `package-inspection.json`, `evidence/*.json`); the Linux
   sanitizer and coverage jobs upload `evidence-linux-sanitizers` and
   `evidence-linux-coverage`. Note the run ID.
2. **Local lanes.** The CI evidence covers 114 of the 164 required entries (see
   [What CI proves](#what-ci-proves)). The rest need your machine: the corpus
   and live lanes (`corpus.*`, `ds1-113c`, `visual.*`, the R6 live
   comparisons), the native workflows CI can't run (`native.<platform>.*`) and
   the performance baselines (`perf.*`). Run them against exactly the packages and
   executables of that run and collect their `ds1edit.case/1` files in one
   directory. `scripts/run_release_checks.py` does this for every automated one;
   see [Local lanes](#local-lanes). Entries you cannot produce are either waived (below) or block the
   release.
3. **Waivers (optional).** Write `waivers.json` (below) for the entries a
   maintainer accepts as not run.
4. **Record.** Check out the candidate commit, clean, and run

   ```
   python -m scripts.equivalence.release_record --run-id <RUN> --version X.Y.Z \
       --waivers waivers.json --evidence-dir <LOCAL_LANES_DIR> \
       --out release/qualification/
   ```

   It checks that the run is a successful `build.yml` run of this repository,
   downloads its artifacts with `gh`, combines the three platform manifests
   into the candidate, refuses a checkout that is not the candidate's source
   state, qualifies it against `test/equivalence/profiles/release-core.json`
   and, only when ready, writes `release/qualification/<digest>.json`. When it
   is not ready it writes nothing there and lists the blocking entries
   (`tmp/release-record/<run>/qualification-not-ready.json` holds the full
   report). Exit 0 ready, 1 not ready, 2 invalid input or unusable evidence.
   `--reference reference.json` supplies the contract/baseline/adapter digests
   the repository does not carry (local lanes); by default they come from the
   committed `ds1edit.contract/1` and `ds1edit.capture/1` files.
5. **Review** the record: the `waived` list, `limits`, the per-entry reasons.
   Commit it (on its own, or with the version bump if the digest is unaffected).
6. **Dry run.** With the record committed and the tag's checkout present:

   ```
   python -m scripts.equivalence.release_record --run-id <RUN> --version X.Y.Z \
       --out release/qualification/ --dry-run-release
   ```

   runs what `release.yml` will run (the same functions): finds the record for
   this checkout, checks the run, downloads the artifacts again, verifies the
   manifests, packages, evidence files and every required result against the
   tag `vX.Y.Z`, and writes the draft release notes to
   `tmp/release-record/<run>/RELEASE_NOTES.md`. Nothing is published.
7. **Tag** `vX.Y.Z`. `release.yml` verifies again, stages the exact candidate
   packages, and creates a *draft* release whose body is the generated notes
   (qualification identity, package hashes and the **Waived checks** section).
   You publish the draft yourself.

If the candidate run's artifacts expire, build and qualify a new candidate;
changing any source input, package, contract, baseline, adapter or the profile
invalidates a record: requalify instead of editing it.

## What a record binds

| Field | Meaning |
| --- | --- |
| `source_state_digest` | Canonical digest of the declared build inputs (below). Also the file name. |
| `commit` | The Git commit the candidate build ran on (`build.yml`'s `head_sha`). |
| `candidate_run_id` | The successful `build.yml` run whose artifacts are released. |
| `release_version` | The version qualified; waivers expire with it. |
| `package_hashes` | SHA-256 of each platform's CPack package from that run. |
| `candidate` | The full `ds1edit.candidate/1` manifest: executables, build, approved contract/baseline/adapter digests, profile digest. |
| `profile` | ID and digest of `test/equivalence/profiles/release-core.json`. |
| `required` | Every required `id@lane/platform`, its status, reasons and whether it was waived. |
| `waived` | The waived entries, each with the waiver (case id, reason, reviewer, expires_version). Listed apart from `required`'s qualifying entries. |
| `review_dispositions` | Exact case/issue IDs accepted by review (performance, defect), each with rationale, evidence and reviewer. |
| `results` | Every evidence object the verdict was computed from (cases, review dispositions and waivers, defect lists). |

The record is bound to the run's evidence: every file in a candidate
artifact's `evidence/` and `package-inspection.json`, and in the
`evidence-linux-sanitizers` and `evidence-linux-coverage` artifacts (which
`release.yml` downloads too), must equal a result the record holds; each
platform must have `evidence/ci-<platform>.json`; `input_artifacts` must list
the record's results one-to-one; and no result for an entry CI produces may
differ from the run's own case. A record that omits a failing CI case cannot
pass.

The release workflow recomputes the verdict from `results` with the tagged
profile and refuses the record if it is not ready, if its per-case results or
waived checks differ from the recomputation, if its digest does not match its
content, if the record was qualified for another version, if any evidence file
in a candidate artifact is not part of the reviewed record, or if any
downloaded package hash differs. Bulk evidence (screenshots, captures,
extracted packages, logs) stays in the retained local evidence bundle, not here.

## Waiver policy

A waiver is the maintainer saying "release without this check". It is the only
way to release with a required entry unqualified, and it is deliberately narrow.

```json
{
  "schema": "ds1edit.review/1",
  "dispositions": [
    {"kind": "waiver", "id": "corpus.ds1.read-all", "platform": "windows-x86",
     "reason": "no vanilla 1.13c install on the release machine this time",
     "reviewer": "maintainer", "expires_version": "2.2.1"}
  ]
}
```

(A bare list of such objects is accepted by `release_record --waivers` too.)

* **Exact.** `id` is one exact case ID (after `{platform}` expansion) and
  `platform` names the platform; wildcards (`* ? [ ]`) and surrounding
  whitespace are invalid, as is a waiver for an entry the profile does not
  require. Optional `lane` narrows it. `reason`, `reviewer` and
  `expires_version` are required and non-blank.
* **Per release.** `expires_version` must equal the version being released
  (`--version`, the tag without `v`); a waiver for another version is
  invalid, so a waiver can never carry over to the next release. A waiver with
  no release version to compare against is invalid.
* **Only for what never ran.** A waiver excuses a required entry only when its
  status is `missing`, `not_run` or `unavailable` (and, for a case that did
  not run, the consequences of that: no inputs compared, features or control
  not shown). It never excuses a `mismatch`, a `partial` result, a violated
  `rejected_expected`, a duplicate, or evidence that is stale for the
  candidate; such an entry stays blocking and the report lists the waiver
  under `rejected_waivers` with the reason. A waiver for an entry that
  qualifies is reported as unused.
* **Never these.** Waiving any of the following is invalid input (exit 2):
  every `package.*` check, `portable.ctest`, `portable.python-unittest`, the
  sanitizer lane (`sanitizer.*`, `control.sanitizer.*`), any profile entry
  marked `"waivable": false`, and **every entry CI produces evidence for**
  (everything in the "What CI proves" table, `coverage.production` included):
  a result CI should have produced and did not is a broken job, not a lane the
  maintainer cannot run. A sanitizer failure is a mismatch and can never be
  waived either. Only the local lanes (corpus, live, native, performance) and
  comparisons without a recording can be waived.
* **Plain text.** Waiver fields may not contain control characters or line
  breaks; the release notes escape Markdown and HTML in them.
* **Visible.** `ready` stays true only if every non-waived required entry
  qualifies. The report lists waived entries apart (`waived`, `waivers`, the
  per-entry `waived` flag, `totals.*.waived`), and `release.yml` puts a
  **Waived checks** section (case ID, platform, status, reason, reviewer) into
  the draft release notes.

## Local lanes

`python scripts/run_release_checks.py --game-dir <1.13c install>`, once on each
platform, downloads the candidate, checks out its source in a folder of its own,
runs the automated lanes and shows what the gate makes of each result. The
commands it runs, from a clean checkout of the candidate's commit:

| Entries | Commands |
| --- | --- |
| `corpus.*` | `baseline --sibling-names`, `ds1_sweep` (no `--limit`), then `local_cases corpus` |
| `visual.*` | `render_cases run --ci-evidence evidence/ci-windows-x86.json` (the features unit tests prove come from the candidate's own CI evidence) |
| `ds1-113c`, `control.ds1-113c.*` | `ds1_reference --build-matrix` with a d2-fleet member, then `local_cases ds1` |
| `palette-nearest-113c` (live) | `capture_palette capture` with a d2-fleet member, then `local_cases replay --id palette-nearest-113c` |
| `decoders-113c`, `visual-values-113c` (live) | `original_capture capture --id ID` with a d2-fleet member, then `local_cases replay --id ID` |
| `native.<platform>.selftest` | `native_smoke run --only selftest` |
| `perf.*` | next section |

`local_cases` refuses (exit 2, nothing written) a checkout that is not the
candidate's source, a corpus manifest other than the one `visual-core.json`
pins, a sweep that skipped a map, a committed capture, and any probe
the candidate does not name. Take the probes from the run's
`probes-windows-x86` artifact: one you build yourself has another hash.
Keys the game's own tables name but its archives do not hold are listed in the
case (`coverage.unresolved_keys`), as is the archive without a listfile; neither
fails it.

## Performance lane (`perf.*`)

Five entries per platform: `perf.first-open`, `perf.map-switch`,
`perf.decode-repeat`, `perf.export-repeat` and `perf.shutdown`. They come from
measurements of the **candidate's own package**, on a host for that platform:

1. Download `candidate-<platform>` from the candidate run and extract the
   package into a directory you own. Add a `Ds1edit.ini` there that names the
   vanilla 1.13c install with `d2_install`.
2. Run the benchmarks and the frame-rate test against the extracted `ds1edit`:

   ```
   python -m scripts.equivalence.benchmarks run \
       --profile test/equivalence/profiles/performance-core.json \
       --env-dir <extracted> --exe <extracted>/ds1edit --out-dir tmp/perf-run
   python scripts/perf/fps_test.py --exe <extracted>/ds1edit \
       --game-dir <1.13c install> --offscreen --out-dir tmp/fps-run
   python scripts/perf/switch_test.py --exe <extracted>/ds1edit \
       --game-dir <1.13c install> --offscreen --out-dir tmp/switch-run
   ```

3. Turn them into cases:

   ```
   python -m scripts.equivalence.perf_cases \
       --manifest candidate-<platform>.json --records tmp/perf-run \
       --fps-summary tmp/fps-run/summary.json \
       --switch-summary tmp/switch-run/summary.json --out <LOCAL_LANES_DIR>
   ```

`perf_cases` refuses (exit 2, nothing written) any record of an executable the
manifest does not name. It writes `perf.first-open` from the
`map-open-headless:*` workloads, `perf.decode-repeat` from `export-raw-*` (the
packaged editor decoding real DT1 and DCC), `perf.export-repeat` from
`export-compose-*`, and `perf.shutdown` from the shutdown time every windowed
selftest prints. The probe decode workloads run a test binary that is not in
the package, so they are not counted. `perf.map-switch`
comes from `switch_test.py`: the editor's own loading time for each map opened
through the area browser in one session, first into another tileset and then
inside it. Drawing and memory growth are not measured. A later run is compared
with `profiles/switch-baseline-<platform>.json`, a copy of an earlier
`summary.json`, once one is committed.

A benchmark record is `pass` only when memory was observed. Windows reads peak
working set and handles; macOS reads the lifetime peak physical footprint and
open descriptors (`proc_pid_rusage`, `proc_pidinfo`); Linux reads `VmHWM` and
`/proc/<pid>/fd`. A record without them is `partial`, and so is its case.

**Review.** `coverage.comparison` is `baseline` when the platform has no
baseline yet (`test/equivalence/performance-baselines/<platform>/`, and for
shutdown, `profiles/fps-baseline-<platform>.json` with `shutdown_ms`). Then the
case qualifies as it is. When a baseline exists the comparison is
`unreviewed` (or `incomparable`), with the median ratio per workload in
`coverage.comparison_detail`. A maintainer then records a `performance`
disposition for that exact case and platform, with the rationale, the reviewer
and the evidence looked at. `within_budget` is never produced: no reviewed
budgets exist yet.

## What CI proves

`build.yml` turns each job's `ctest --output-junit` into `ds1edit.case/1`
evidence with `scripts/equivalence/ci_evidence.py` and uploads it in the
candidate artifact (`evidence/ci-<platform>.json`). Every case is bound to the
job's source digest and, where the profile requires an executable binding, to
the hash of the named test executable in that job's manifest. CI never claims
a local lane. For the portable and sanitizer entries of `release-core.json`:

| Required entry | Proved by |
| --- | --- |
| `portable.ctest` | every CTest of the job (count and failures from the JUnit file) |
| `portable.python-unittest` | the `py_*` CTests, with the counts `unittest` prints. A skip is partial unless its reason starts `applies-to=<platform[,platform]>:` and excludes the job's platform (e.g. the Windows-only WPR tests); such skips are disclosed in the case (`not_applicable_skips`) |
| `palette-nearest-113c` (portable) | `equivalence_palette_replay`: the replay's own case, re-attested to the job |
| `editor.undo.tiles` | CTest `editor_undo` |
| `editor.edits.objects-paths` | CTest `object_path_edits` |
| `editor.map-isolation` | Unity `test_map_slots_keep_independent_histories` (`editor_undo`), `test_object_undo_is_per_map` (`object_path_edits`) |
| `ds1.save.backup` | `ds1_save`: numbered backup, existing slot left alone, failed backup rename, publish rollback |
| `ds1.save.tmp` | `ds1_save`: tmp save beside the map, failed tmp save |
| `ds1.save.write-failure` | `ds1_save`: short write, tile byte, close, denied open, backup rename, publish and rollback, tmp save, copy-on-save, legacy wrapper |
| `project.save-redirection` | CTest `resource_resolution`; `ds1_save` copy-on-save; `project` redirect tests |
| `ds1.format.matrix` | CTest `ds1_format` and `ds1_cases` (`test_reader_matches_every_authored_expectation`); the version features are the versions the fixture generator really contains |
| `dc6.*`, `dcc.*` (7 entries) | the per-case lines of `visual_reference_probe_decoder_cases` |
| `export.images` | `asset_export_smoke`, `visual_export_images` (png, apng, delays, transparency), `export_progress` (cancellation) |
| `adversarial.core` | `adversarial_core`, `adversarial_regressions`, `adversarial_codecs` |
| `control.palette-nearest-113c.*` (4), `control.visual-values-113c.seven-bit-mask`, `control.decoders-113c.*` (2), `control.compose.priority-reversal`, `control.export.wrong-delay` (Windows) | the named `unittest` methods of `py_equivalence_controls`, `py_visual_values`, `py_decoder_cases`, `py_export_images`, which feed a deliberately wrong model to the real comparison and require a difference |
| `sanitizer.core` (Linux) | the whole `-L portable` CTest run under ASan + UBSan |
| `control.sanitizer.detector` (Linux) | CTest `sanitizer_detector_control`: a seeded heap overflow that passes only when ASan reports it (`test/cmake/sanitizers.cmake`) |
| `coverage.production` (Linux) | the `ds1edit.coverage/1` report of the coverage job. **Pass rule: the report was read and has at least one instrumented production module. There is no coverage threshold**: the entry asks that a report exists (`kind: report`), not how high it is. Partial coverage passes with the line/branch totals and the uninstrumented modules disclosed in the case, never hidden; a missing, unreadable or empty report is `unavailable`, which can not be waived |
| `package.<platform>.*` | `package_check` (`package-inspection.json`) |
| `native.<platform>.cli-help`, `.no-game-startup`; `.platform-startup` on Windows and Linux | `native_smoke run --ci` on the extracted package |

`ci_evidence` fails closed: a failing check is a `mismatch` (also when the
CTest that owns it failed or timed out), a check that did not run or was
ignored leaves the case `partial`, none run is `not_run`. Python checks are
keyed on `Class.method`. The palette replay is re-attested only if it ran on
this checkout's `HEAD` with a clean tree. A test
rename breaks `test_ci_evidence` (every named check must exist), not a release.

**Required entries no CI test proves**, which therefore stay missing until a
local lane (or a waiver) supplies them:

* `visual-values-113c` and `decoders-113c` (portable on all platforms, and live:
  8 entries), only while the repository has no recording of the original's
  answers. `original_capture record` makes both
  ([how](../../test/equivalence/README.md#decoders-and-lookups-decoders-113c-visual-values-113c)).
  Once they are committed, CI proves the 6 portable entries like the palette's
  and they can no longer be waived.
* the local lanes: `corpus.*` (10), `ds1-113c` and the R6 live comparisons plus
  `control.ds1-113c.*` (6), `visual.*` (in the corpus lane), `native.<platform>.*`
  (13: `selftest`, `clean-environment` and the two `gui-*` on every platform,
  and `platform-startup` on macOS) and `perf.*` (15).

Pass `--only selftest` to a local `native_smoke run`: the gate refuses two
results for one entry, so a second `cli-help` would block the release.

## Source state

`source_state_digest(root)` hashes, in sorted order, the relative name and Git
blob ID of every declared build input: `src/`, `assets/ui/`, `assets/editor/`
(without the generated `pal*.bin`, `cmap*.bin`, `gamma.dat` and `version`),
the top-level `assets/*.ini` that CMake globs, `Ds1edit.ini.sample`,
`allegro5.cfg`, `cmake/`, `CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json`,
`test/`, `scripts/`, `tools/d2mpq.py`, `LICENSE`, `NOTICE` and `README.md`.
Python caches, `.git/` and this directory are excluded. A `${CMAKE_SOURCE_DIR}`
reference in the CMake files to anything outside that set is rejected as an
undeclared dependency.

In a Git checkout a tracked file contributes its **committed** blob ID
(`git ls-files -s`), not a hash of whatever the working tree holds, so
`core.autocrlf`, `core.eol` and editors cannot change it: Windows, Linux and
macOS checkouts of one commit agree. Only a tracked file that was really edited
and an untracked-but-declared input are hashed from their raw bytes
(`--no-filters`), which is why a dirty tree has a different digest from the CI
checkout of its commit. `.gitattributes` keeps the committed text inputs LF
(`*.ini`, sources, scripts, CMake, JSON, YAML); `assets/editor/obj.txt` is
stored as committed (its bytes are pinned by `visual-core.json`). Qualify a
candidate that CI built from committed sources.

## What `build.yml` must upload

Per platform job (`windows-x86`, `linux-x86_64`, `macos-arm64`), after CPack,
`package_check` and the CI evidence step, one artifact named
`candidate-<platform>` containing exactly:

- the CPack package, unrenamed: `DS1Edit-<version>-win32.zip`,
  `DS1Edit-<version>-linux-x86_64.tar.gz` or `DS1Edit-<version>-macos-arm64.tar.gz`;
- `candidate-<platform>.json`: a sealed `ds1edit.candidate-platform/1` from
  `qualify.platform_manifest(platform, package, executables, run_id, source, build)`
  where `run_id` is `${{ github.run_id }}`, `source` is
  `{commit, source_state_digest, dirty, dirty_sha256}` computed in that job
  before building, `build` names the configuration and compiler, and
  `executables` maps names to every binary whose results the record will cite
  (`bin/ds1edit`, the bundle's binary and every `test_*` executable, which the
  evidence binds to). `platform_manifest` also adds the executables inside the
  package as `package:<path>` (`package:ds1edit`,
  `package:ds1edit.app/Contents/MacOS/ds1edit`, `package:ds1edit.exe`):
  packaging drops the build-tree RPATH on macOS and Linux, so the shipped CLI
  binary is not byte-identical to `bin/ds1edit`;
- `package-inspection.json` from `package_check` (optional but recommended);
- `evidence/*.json` from `ci_evidence` (optional; `ds1edit.case-set/1`).

The Windows job also uploads `probes-windows-x86`: `test_ds1_reference_probe`,
`test_palette_reference_probe`, `test_visual_reference_probe`,
`test_lookup_reference_probe` and their DLLs, for the local lanes. It is not
part of the candidate.

The sanitizer and coverage jobs upload `evidence-linux-sanitizers` and
`evidence-linux-coverage` (`ds1edit.case-set/1`), which `release_record`
downloads next to the candidates; they are not part of the released artifacts.

`release.yml` rejects extra files in the candidate artifacts (only the package,
its manifest, `package-inspection.json` and an `evidence/` directory of `.json`
files are allowed), evidence files that are not part of the reviewed record, a
manifest whose run ID, commit, source digest, package or executables differ from
the record, and a package name whose version is not the tag's.
