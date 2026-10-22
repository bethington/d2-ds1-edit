# Original 1.13c palette pilot

The production `palette_find_closest` probe agrees with the original D2CMP
routine over **284 distinct authored palette/query tuples**. A constant-index
control differs on 281 vectors (first `exact-002`); swapping red/blue query
channels differs on 235 (first `exact-001`). These controls establish that this
comparison detects both kinds of wrong model on this finite set.

Inputs cover 255 exact nonzero palette colours, a 27-point RGB grid, a duplicate
colour, and an equidistant tie. Transparent index 0 is deliberately excluded.
The two tie cases also give transparent entry 0 the exact query colour, so
incorrectly including it is observable. This does not establish equivalence for
all palettes, all RGB values, PL2 decoding/channel order, or complete rendering.

Original evidence: Ghidra `/Vanilla/1.13c/D2CMP.dll`, `x86:LE:32:default`,
`0x6fe19d30`–`0x6fe19d9f`, RVA `0x9d30`, 112 bytes, SHA-256
`83931990311c2210742ec01205318118263a2a6cdb1be5aeb729f9f3b9611ee4`.
`RET 0x14` and stack reads establish the five-argument stdcall entry. The routine
reads palette bytes 0, 1, 2 at stride 4, squares the corresponding query
differences, and updates the best index only on strict unsigned decrease.
It has no callees or global references; the original PE relocation directory
has no sites intersecting these bytes. The recipe passes palette+4 and count
255, then adds 1 to the relative return index. Count 255 also leaves the high
return bytes zero. No hidden entry-register input was observed in disassembly.

Live capture used a newly allocated disposable `lod-113c` member on docker-1,
slot 1, with the original Game.exe hash
`74fe9c092a521f7710392548c82f81544e531107db2358617e83818874db40a2`.
The adapter checked the mapped target DLL's file SHA-256 through the existing
deployment, verified live function bytes before each call, staged an owned
1024-byte palette, and watched that whole range. File identity was measured once
per disposable session; routine bytes remained checked per vector. No palette
writes were observed. No game DLL or artwork is included here.

The tracked reference capture contains original scalar answers, authored inputs,
and provenance. Candidate answers came independently from the C probe linked to
`src/core/palette.c`. Current authored Python tests also cover unavailable
privilege, wrong identities/ABI, process failure/timeouts, truncated inputs, and
unexpected writes. Seven native malformed-length/output-path checks returned
nonzero. Full release qualification still requires the remaining approved lanes.

```bash
python -m scripts.equivalence.capture_palette --baseline test/equivalence/fixtures/palette-nearest-baseline.json --contract test/equivalence/contracts/palette-nearest-113c.json --inputs test/equivalence/fixtures/palette-nearest-inputs.json --fleet-root PATH_TO_D2_FLEET --host REFERENCE_HOST --port REFERENCE_PORT --out tmp/equivalence/NEW_CAPTURE.json
```

Authentication uses `D2FLEET_TOKEN`, which is never saved in capture artifacts.
Capture requires the exact declared adapter/transport digests; changing them
requires reviewed contract regeneration and a fresh original capture. Existing
capture paths are not overwritten. A failed or capped capture is not a pass.
