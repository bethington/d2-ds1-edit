# Release testing behavior ledger

Scope: vanilla 1.13c. Passing counts describe the cases actually run, not line or
branch coverage. Native Linux/macOS evidence remains pending; CI configuration
alone does not establish those platforms passed.

| Feature / contract | Package | Required lanes / platforms | Inputs and measured evidence | Status / limits |
| --- | --- | --- | --- | --- |
| Golden runner result integrity | A | Portable; Windows, Linux, macOS | 27 authored tests: process exit, timeout, stale/corrupt output, missing selected cases, arguments, artifacts, atomic updates | Windows passed; other native platforms pending. No game image expected values changed. |
| Contract / capture / comparison identity | B | Portable; all three | 22 authored tests: digest/schema/original identities, outputs and memory writes, declared vector count, explicit address mask, marginal axes, duplicate inputs | Passed locally; finite axes never imply all combinations. |
| Original corpus manifest | B | Local corpus | Ordered four-archive resolution; 11 fake-archive tests; corrected-reader selfcheck over eight known-good tables; 29,688 effective resources including 2,276 DS1s | Final manifest generated. No patch listfile and one unresolved DT1 block corpus qualification. |
| `palette-nearest-113c` | B | Portable and live; all three editor platforms | 284 distinct authored tuples: 255 exact colours, 27 grid points, duplicate and equidistant cases; original DLL/file/routine/ABI checks; two live captures | Windows candidate agrees on 284/284. Constant control: 281 differences; channel swap: 235. Only nearest-colour lookup, not PL2 decoding or full rendering. |
| Recorded palette replay | B | Portable; all three | 10 authored orchestration tests plus real compiled C probe replay; source/executable/build identity, absent dependencies, failed process with output, query ordering/cardinality | Windows passed; Linux/macOS CI configured, execution pending. |
| Real DS1 reader/version matrix | C | Portable; all three | 19 authored full snapshots across versions 2–18, empty objects, compatible short group tail; ten native tests including eight malformed required-prefix checks | Windows passed. Required-prefix validation fixed after eight failing checks; optional-tail hardening, save preservation, corpus and game-loader comparison remain pending. |
| Checked DS1 saving | C | Portable, corpus, selected live comparisons | 16 native tests: partial/late writes, byte/close/open/backup/publish/rollback failure, TMP recovery, backup000 collision, copy-on-save, parent failure, counter persistence, exclusive staging, protected legacy saves; 19 Python tests; independent v18 interpretation and real reload | Windows fault/protection tests pass. Canonical preservation agrees on 17/19; v2/v3 are safely rejected before filesystem/state changes under the approved guard. Rejections are separate from passes: required_ready=false and preservation gate fails. |
| Real editing / undo / map isolation | C | Portable; all three | Five actual tile/undo cases plus seven object/path cases using production code and memory bitmaps; raw save/reload snapshots; full structs checked for undo | Windows passed. Fixed empty-list deletion creating an object and off-map path insertion after RED tests. GUI input/native resize and asset reload remain outside this harness. |
| Catalogued DS1 reader / dependencies | C | Local corpus; Windows measured | All 2,276 maps parsed, 2,261 distinct payloads; all eight catalogued versions; three real capacity-growth tests; 30 authored identity/accounting tests | Overall 2,264 pass, 12 unavailable due to unresolved siege/debris.dt1. Patch enumeration incomplete. Source/executable identities recorded; no TXT join, DT1 decode or rendering claimed. |
| Original DS1 loader comparison | C | Live required | Original D2Common identified; retained RVA b560; authored comparison controls detect changed fields and wall-layer order | Both discovery cases unavailable. Complete function bytes, custom ABI/state and raw-stage observation recipe missing. No speculative calls; required writer-feature matrix remains blocked. |
| Visual decoders / composition / exports | D | Portable, corpus, live contracts | Existing native tests; six core screenshots initially compared | Five core image mismatches unresolved; release-required. |
| Malformed inputs / resources / sanitizers / performance | E | Portable and supported sanitizer host | Approved plan; no measured production line/branch coverage yet | Not run; release-required. |
| Native packages / GUI workflows / combined qualification | F | Windows x86, Linux x86_64, macOS arm64 | Initial Windows ZIP/help/GUI smoke only | Clean-environment, other platforms, source/artifact-bound qualification pending. |

Local logs and raw artifacts are in the isolated worktree's ignored
`.superpowers/sdd/2026-10-21-testing-*/` and `tmp/equivalence/`. The tracked
[palette pilot](../../test/equivalence/palette-pilot.md) includes its original
evidence, bounds, and exact reproduction commands. No release was published.
