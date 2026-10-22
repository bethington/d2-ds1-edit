# Indexed decoder evidence

The portable decoder lane compares six authored cases through actual production
DC6, DCC and DT1 code. It checks indices before palette conversion, signed
origins, frame/direction order, dimensions, stride and source flags. DCC capture
observes the existing pixel writes and equal-cell copies; it does not implement
another bitstream decoder. DT1 uses `dt1_add`, real block/subtile parsing,
bitmap drawing and the existing index cache, with only file transport replaced.

Run after building:

```sh
python -m scripts.equivalence.decoder_cases \
  --profile test/fixtures/visual/authored-cases.json \
  --probe tmp/build-vs2022/test/Release/test_visual_reference_probe.exe \
  --out-dir tmp/equivalence/decoders
```

Use `tmp/build-linux/test/test_visual_reference_probe` for the isolated Linux
build. CTest registers this finite authored lane as `decoder_authored_replay`.
`authored_ready=true` applies only to these vectors;
`original_game_qualified=false` remains explicit. Results identify source,
compiler, executable, driver and input bytes. Child failures, missing fresh
files, wrong metadata, malformed buffers and changed identities cannot pass.
Every selected case is accounted for even when the probe identity is unavailable.

Rows are top-down and palette index zero is transparent. DC6/DCC write masks
record explicit writes, including literal zero, separately from skips; they
are not alpha masks. DT1's existing cache does not observe that distinction, so
its mask is null. DT1 origins describe subtile coordinates before the production
bitmap's Y adjustment, with tile orientation/key/rarity/animation/roof metadata
also emitted. DC6 flip flags are retained without assigning an unverified game
effect. Authored DCC size hints are unverified against the original game.

On 2026-10-22 the Windows x86 and Ubuntu x86_64 authored replays each passed all
six cases. Nineteen DCC native cases include every truncated prefix of the moving
cell stream, declared substream overrun, same/changed cells, duplicate RGB
colours, transparent reuse and failure/retry behavior. Six DT1 loader cases
cover metadata, both pixel paths, reference retention, unsafe offsets, truncated
payloads/RLE and excessive geometry. The reproduced subtile-offset crash was
confirmed by a symbolized Linux ASan stack in `dt1_fill_subt`; validation now
rejects it before bitmap construction. Both frame and direction decode budgets
are finite; DT1 uses at most 64 Mi pixels across blocks in one input.

A separate local smoke run used eight manifest-identified vanilla resources,
direction zero only. Seven decoded: three DCCs, three DC6s and `cliff1.dt1`.
`barracks.dt1` was rejected with its original 4/1 header; existing documentation
also records six such older-format resources. Their use by the 1.13c game has
not been established. This is an explicit compatibility question, not an excuse
to reinterpret their layout or count the rejected resource as a pass. Licensed
payloads and output frames remain ignored local artifacts.

Ghidra's existing bridge became available during this work. Its original
`FixupCelDataLayout` at D2CMP RVA `0x15d10` checks magic 7 before fixing pointers;
that does not prove every possible game loading route rejects older files.
Original DCC routines at RVAs `0x140a0`, `0x13b70`, `0x13780` were recovered with
decompilation and assembly. They consume hidden EAX/ESI inputs in addition to
the reported prototypes; the direction routine also enters a critical section
and calls an allocator. These are discovery evidence, not safe standalone APIs.
The REA native provider itself still reports `provider_unavailable` because
`GHIDRA_INSTALL_DIR` is unset. No client/provider configuration was changed.

The [discovery record](contracts/decoders-113c.json) is deliberately not an
executable comparison contract. Complete function byte identities, state and
ownership recipes, verified original output capture, macOS replay, composition
and export checks remain required before package D can be qualified.
