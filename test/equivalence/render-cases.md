# Pinned visual diagnosis

`profiles/visual-core.json` selects the six existing core maps from identified
vanilla 1.13c archives. It binds map and Act palette bytes, the sample INI,
editor/UI assets, gamma 1.20, zoom 1:4, empty overlay and isolated preferences.
The observation phase is after loading and before the first timer tick. Seed
20020101 uses the host C runtime PRNG; it does not promise identical initial
object frames across platforms or that every object starts on frame zero.

The baseline is a separate render-policy derivative of the resource-core
baseline. Its digest is
`f43762c75ed922acac725ab3fe5c717dc4870bf9d11f9890d46cc76c41bf3793`.
All parent binary/archive/resource identities are unchanged. Missing patch
enumeration and the unresolved `debris.dt1` remain explicit baseline limits.
Licensed files, baselines and render outputs stay in ignored local artifacts.

Run from the repository root, supplying local paths:

```sh
python -m scripts.equivalence.render_cases \
  --profile test/equivalence/profiles/visual-core.json \
  --baseline PATH/visual-baseline.json --candidate PATH/ds1edit \
  --game-dir PATH/vanilla-113c --out-dir tmp/renders \
  --decoder-probe PATH/test_visual_reference_probe \
  --exports-probe PATH/test_export_image_probe \
  --composition-probe PATH/test_compose_render
```

Windows native executables use the `.exe` suffix. `build-info` and
`--build-info` emit JSON before runtime/configuration initialization. The
adapter checks a Release executable's source snapshot, compiler/platform,
recipe digest and executable hash. It checks identities again after the run.
The native source scope includes production headers, build/configuration files,
the composition probe and Unity inputs. Data/runtime selection is bound by the
profile separately. This does not establish package dependency closure.
Local archive reading also requires `mpyq`, used with `tools/d2mpq.py` for
the game's compression variants. A missing dependency is recorded as unavailable.

Each map renders twice in an owned directory with child-only preference roots.
Artifacts retain verified map bytes, parsed header/dependencies and their
identities, PL2 source bytes, the exact INI, native diagnostics, both actual
PNGs, the reference copy, pixel hashes, difference PNG and bounds. Gamma is
accepted only when the editor's reported value exactly matches the profile.
Fresh production-backed replays execute six indexed-decoder cases, ten export
files and six composition cases; missing feature probes remain unavailable.

The first local run exposed a harness error: writing `1.2` did not match the
editor's exact-string gamma parser and left gamma at 0.60. Its twelve images
and original results are retained with a companion invalidation record. The
adapter now writes `1.20`; regression tests reject wrong/missing applied gamma.
No reference or tolerance was changed.

The corrected Windows x86 run on 2026-10-22 produced:

| Map | Different pixels at tolerance 0 | Repeat renders |
| --- | ---: | --- |
| act1_town | 147,202 / 1,920,800 | Identical |
| act1_cave | 0 / 290,000 | Identical |
| act2_desert | 5,615 / 858,000 | Identical |
| act3_jungle | 134,347 / 879,120 | Identical |
| act4_fortress | 5,361 / 382,800 | Identical |
| act5_town | 136,310 / 1,344,800 | Identical |

All three authored feature groups passed in that run. The report is five
mismatches and one partial, with `required_ready=false`. Exact comparison uses
tolerance zero; earlier review measurements used tolerance four.

The native Ubuntu x86_64 run also produced identical repeats for all six maps
and passed all three authored feature groups. Historical-reference differences
were respectively 148,299; 95; 5,652; 134,347; 8,052; and 136,683 pixels. Its
report records six mismatches. The host CRT PRNG and resulting initial object
frames are not portable; the cause of the measured cross-platform differences
has not been established by a native state capture. Neither platform is
substituted for original-game qualification.

The historical reference commit `908b8c9` describes regenerated editor output
with pinned zoom/seed, but supplies no archive, exact configuration, input or
per-object state capture. The references are diagnostic regressions, not
original-game output. Reproducibility of current renders rules out variation
between those repeated runs; it does not identify the reference mismatch's
cause. Applied native palettes, tile-cache indices and per-object chosen frames
are not yet captured by this adapter. Those stages and independently observed
original behavior are still needed to locate the first difference and resolve
each mismatch. A matching cave screenshot therefore remains partial too.

Eleven authored transport tests cover wrong input/reference identities, accidental
overlay/preferences, unpinned seed/phase, incomplete feature selection, stale
binary, absent output, wrong applied gamma, changed driver and missing originals.
They test the harness; their mock images do not establish game correctness.
