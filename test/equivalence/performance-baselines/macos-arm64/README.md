# macOS arm64 performance baseline

Recorded 2026-12-14 for DS1Edit 2.2.1. Not reviewed: no maintainer has set a
budget against these numbers, so every comparison reports `unreviewed`, never a
pass or a regression.

## What was measured

| | |
| --- | --- |
| Source | `b0895dc` (main after PR #43) |
| Package | `DS1Edit-2.2.1-macos-arm64.tar.gz`, sha256 `ca5888ef1cab6c7912c4fa2a25ef30e24b4ba69e5a4b62e7c9e642168f94fb77`, extracted; its `ds1edit` is sha256 `c0c5cf71...84fd` |
| Build | Release, AppleClang 17.0.0, Ninja, Homebrew Allegro 5.2.11 |
| Host | Mac mini, Apple M4, 10 cores, macOS 26.6.2 (`macOS\|arm64\|arm`) |
| Game data | Diablo II LoD 1.13c (archive sizes are in each record) |
| Profile | `test/equivalence/profiles/performance-core.json`: 3 warm-ups, 10 measured runs, each a fresh process |

Medians, in milliseconds:

| Workload | Median | Cold start |
| --- | ---: | ---: |
| map-open-headless: act1_cave | 184 | 185 |
| map-open-headless: act2_desert | 229 | 224 |
| map-open-headless: act4_fortress | 374 | 366 |
| map-open-headless: act3_jungle | 377 | 376 |
| map-open-headless: act1_town | 397 | 408 |
| map-open-headless: act5_town | 733 | 722 |
| decode-dcc-probe / decode-dc6-probe | 10 | n/a |
| export-compose-ne-wl-hth | 91 | n/a |
| export-raw-dcc-necromancer | 108 | n/a |
| export-raw-dt1-floor | 265 | n/a |

Each record's `cold_stats` holds its first-run sample apart from the warm
distribution. Here that sample is a new process but not a cold disk: the
archives were already in the OS file cache from an earlier run, so cold and
warm times are close. In the first run of this session, before the cache was
warm, act1_town's cold sample took 735 ms.

Every output check passed. Two runs on the same host differed by under 7% at
the median.

Not covered:

- **Memory and handle counts.** The resource observer exists only on Windows,
  so these records are `partial`, flagged `resource_observer_unavailable`.
- **Map switching inside one session.** `map-switch-shared-and-different-tilesets`
  is `not_implemented` in the profile.
- **The gate's `perf.*` entries.** Nothing yet turns these records into the
  `ds1edit.case/1` files `release-core.json` asks for (`perf.first-open`,
  `perf.map-switch`, `perf.decode-repeat`, `perf.export-repeat`, `perf.shutdown`)
  on any platform. Until something does, those entries need a waiver.

The interactive frame rate is recorded separately, in
`test/equivalence/profiles/fps-baseline-macos-arm64.json`, which
`scripts/perf/fps_test.py` uses by default on macOS. That display runs at
24 Hz (4096x2160 DCI), so the wall rate there is vsync (24.2 fps). Use
`render_avg_ms` to track the editor itself.

## Comparing a later run

```
python -m scripts.equivalence.benchmarks run \
    --profile test/equivalence/profiles/performance-core.json \
    --env-dir <extracted package with a Ds1edit.ini naming d2_install> \
    --exe <that package>/ds1edit \
    --probe build/test/test_visual_reference_probe \
    --build-dir build --repo . --out-dir tmp/perf-run
python -m scripts.equivalence.benchmarks compare \
    test/equivalence/performance-baselines/macos-arm64/<workload>.json \
    tmp/perf-run/<workload>.json
```

`compare` reports `incomparable` when the host class, compiler, build
configuration, repetitions or inputs (including the archive sizes and dates)
differ. Otherwise it reports `unreviewed` with the median ratio.
