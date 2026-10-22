# Vanilla resource resolution evidence

The explicit local profile in `fixtures/resource-cases.json` selects 37 resource
paths plus four archive listfiles. It covers all four archive owners, the eight
represented resource types, six core table names, all five Act palettes and all
eight catalogued DS1 versions. Every declared path remains required even when
missing. This is a finite byte/owner profile, not decoder or rendering proof.

`test_resource_probe` uses actual installation resolution, resource ordering and
MPQ extraction. Its embedded source/compiler/platform identity is verified
against `resource-probe-sources.json`. Python independently reads the same
identified archives, then checks native output bytes, sizes and selected archive
owner. A plausible output after a child failure cannot pass. Each run retains
per-case payloads, logs, identity records and results under an owned directory.

```powershell
python -m scripts.equivalence.resource_cases `
  --baseline tmp/equivalence/vanilla-113c-baseline-resource-core.json `
  --game-dir F:/D2VersionChanger/VersionChanger/LoD/1.13c `
  --probe tmp/build-vs2022/test/Release/test_resource_probe.exe `
  --out-dir tmp/equivalence/resources
```

## Initial measurement, 2026-10-22

Against baseline
`551d6e76f545a48d7166809effe38a6ac583d33bcbfdd97a570874be666f6aca`,
run `resource-corpus-5q3rnbi7` selected 41 cases: 39 pass, two unavailable,
39 distinct passing payloads. Passing archive owners: patch 8, expansion 9,
data 19, character 3. There were no byte or owner mismatches.

All three available listfiles match the independent reader exactly. Their block
flags are `0x80030200` (exists, compression, encryption and adjusted key), so
this exercises actual encrypted/compressed members. Patch has no listfile;
its unavailable result cannot mean a complete empty index.

The other unavailable case is `data\global\excel\monstats2.txt`: absent from
the earlier manifest, but subsequently found by an explicit query in the
identified patch archive. It is not missing from the installation. A separately
named expanded baseline is being generated with the existing builder's
`--extra-names` interface, retaining all previous known names plus this profile.
Earlier manifests/captures remain unchanged. Patch enumeration still cannot be
called complete; the strict result remains nonzero and `required_ready=false`.

## Expanded baseline result

Expanded baseline digest:
`5789a4ef17cdba34ee327abc2b354f7c9ad2fa3b1c11ae162b93b54980fdd485`.
It retains all 29,688 prior resources' bytes, sizes, owners, dimensions and
dependencies and adds only `MonStats2.txt` (138,542 bytes, patch owner,
SHA-256 `028483a664eec434d6d54fd933d3245d16ce7ee5271ff9fd1f4612da0e05cf7d`).
Original binary/archive identities are unchanged; there are now 29,689 known
resources. Earlier captured evidence remains bound to its earlier baseline.

The new run `resource-corpus-0ewaylae` selects the same 41 cases: **40 pass,
one unavailable**, 40 distinct passing payloads and zero byte/owner mismatches.
The unavailable case is the patch listfile. The known unresolved `debris.dt1`
and incomplete patch enumeration still prevent complete corpus qualification.
The command returns 1 and `required_ready=false`.

Measured probe source digest:
`e938321cd090abd82aeab67cc3b66b334ef0b2199076b9659a1afc8754e1740b`;
executable SHA-256:
`7d5b1c0a3df9345661c1186a2af94805f9560ea9ed639df3e046d9d8acef23bc`.

## Portable regression coverage

- Six real installation tests: explicit paths win; ordered automatic slots;
  missing/partial installs; case/spaces/trailing separators; archive-named
  directories; bounded invalid detection output. They use only owned files.
- Nine resource/TXT tests use synthetic transport with real resolver/parser/
  fallback logic. Overlay priority is explicit; vanilla uses no overlay.
  Malformed overlay tables retry archives once and restore configuration.
  A moving allocator deterministically tests TXT buffer ownership. The same
  cases pass a standalone MSVC x86 AddressSanitizer build.
- Project tests exercise component boundaries, similar-prefix sibling folders,
  spaces, trailing separators, capacity and complete relative paths. Real
  checked-writer tests prove sibling copy-on-save preserves source bytes and
  an overflowing project destination fails before I/O.
- Eleven Python resource cases and the shared build-identity tests reject wrong
  bytes/owners, failed children, missing/empty/malformed listfiles, empty
  selection, replaced probes and incomplete enumeration.

The demonstrated TXT defect was a read from and return of the old pointer after
`realloc` moved its allocation. Production now returns the new buffer and relies
on `realloc` to preserve bytes. The resolver also rejects virtual names larger
than its scratch capacity before copying or consulting any transport.

Native Linux/macOS execution and broader malformed-input/allocation campaigns
remain required; Windows results do not establish those platforms passed.
