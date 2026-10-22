# Composition and independently decoded exports

`compose_render` now has six authored integration cases using actual COF
parsing, DC6 decoding, palette conversion, bounds and final compositing. They
exercise two overlapping components, two directions with frame-dependent
priorities, signed origins and transparent borders, missing optional/all
components, and the current palette's colour/alpha values. A ninth COF case
covers duplicate component IDs whose first weapon class is empty.

These checks retain the documented alpha-positive overwrite behavior. They do
not establish original game blend modes, palette remapping or component
selection. Only declared COF components are fetched. First occurrence metadata
is preserved independently of whether the weapon class is empty.

The source-identified `test_export_image_probe` emits two APNG files, one tiny
DC6 PNG, four DC6 direction/frame PNGs and three DCC delta-frame PNGs. The ten
files contain twelve decoded frames in total. CTest's `export_authored_replay`
uses Pillow independently to verify every RGBA byte, dimensions, alpha and frame
order, plus PNG chunk CRCs/bounds and APNG control sequence/count/timing fields.
Declared DC6 canvas bounds are 6×9 and 7×7 for the two authored directions.
Their different origins and pixel values make name/direction/frame swaps visible.

```sh
python -m scripts.equivalence.export_cases \
  --profile test/equivalence/fixtures/export-authored.json \
  --probe tmp/build-vs2022/test/Release/test_export_image_probe.exe \
  --out-dir tmp/equivalence/exports
```

Use `tmp/build-linux/test/test_export_image_probe` for the isolated Linux build.
Each replay creates a fresh output root and binds source, compiler, executable,
driver, profile and consumed authored fixture identity. Every selected output
remains represented when the producer is unavailable or fails.

The qualified APNG vectors preserve exact 16-bit numerator/denominator pairs;
equivalent fractions serialized differently are detected. Denominator zero is
retained on disk and interpreted as 100 for duration. The cases cover 1/25,
75/1000, 3/0 and zero delay. They establish no rounding/reduction policy for
unrepresentable or negative input values. An actual native underfilled animation
must return failure and leave a partial file that the independent verifier
rejects; a missing file or crashing control is not accepted as detector evidence.

Regressions exposed malformed DC6 components reporting composition/export
success, an LP64 1×1 image becoming 2×2, discarded bare basenames, partial DC6
and DCC PNG writes reporting success, and APNG close reporting success after a
failed frame call. The shared checked DC6 parser now also serves composition
and export. PNG exports return a positive count only when all requested frames
were written; completed files remain recoverable on a later error. The DC6
asset canvas budget is 64 Mi pixels across directions/frames.

Seven APNG native cases include deterministic failures at the real writer's
stdio boundary; failure injection exists only in the test compilation unit.
Five progress-state cases check cancellation/end/next-task cleanup, bounded
strings and signed counter/percentage arithmetic. They do not qualify the
native event/display cancellation pump or batch cancellation between items.

The PNG/APNG probe links real DC6/DCC and PNG-writing code. Its test support
replaces unrelated archive/project/UI/DT1 services; those paths are outside this
probe's claims. Actual DT1 loading has separate decoder tests. The optional
live DCC CLI smoke case still reports an explicit ignore without its configured
game resource. These authored results do not replace original game composition
observations, native GUI checks, macOS runs or final distribution qualification.
