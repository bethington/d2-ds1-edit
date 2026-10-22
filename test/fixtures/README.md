# Authored DS1 fixtures

These files contain authored values and fictitious DT1 names. No game files or
artwork are needed. Regenerate them from the repository root:

```bash
python test/fixtures/make_ds1_fixtures.py --out-dir test/fixtures/ds1
python -m unittest discover -s test/python -p test_ds1_cases.py -v
ctest --preset default -R 'ds1_format|ds1_cases' --output-on-failure
```

The 19 required cases cover 17 versions (2–18), a zero-object version-18 map,
and a version-12 group tail ending after `tile_x`. Version 11 guards the boundary
immediately before groups appear; version 17 also occurs in the measured 1.13c
corpus. Each map is 3×2, with distinct property bytes in every layer/cell.
Thresholds include act presence, filename lists, legacy orientations, skipped
dwords, object flags, tag/groups, path actions, floor counts, and the pre-group
dword. Generator assertions check declared stream lengths and offsets.

`ds1_cases` invokes the actual reader through `test_ds1_reference_probe dump
INPUT.ds1 --out SNAPSHOT.json`. It compares every snapshot field against authored
JSON and retains results/logs under the build's `ds1-case-results/`. Its explicit
19-case selection prevents a deleted fixture from silently shrinking coverage.
Nonzero probe exits fail even if a valid-looking output file exists.

The `ds1edit.map/1` snapshot stores dimensions including the on-disk plus-one
conversion, act, tag type, filename strings, raw cell properties/orientations,
objects, group fields, and attached paths. Cell order is row, column, layer;
objects/paths keep reader order. Flags/tags/group fields retain their 32-bit bit
patterns. It excludes pointers, drawing caches, random animation starts, and UI
selection state. Filename bytes are represented as Latin-1 JSON characters.

`canonical_map` checks cardinality/types and copies its input. The only map
normalization currently registered is `ds1_writer_upgrade_v18`, with an exact
`source_version`. Apply it to the expected pre-save state; compare the actual
saved state without that rule, so a writer that fails to upgrade still fails.
It changes only the version and cannot hide lost layers, objects or raw values.

`support/editor_test_state.c` owns maps and scratch directories. It links real
DS1 parsing/saving and real project path helpers. DT1 cleanup, asset labels and
preview zoom are excluded; preview coordinate conversion explicitly refuses if
called. Object capacity growth is unavailable in this small-map harness, rather
than replaced by successful allocation stubs; extend it with the production
growth implementation before a large-object corpus sweep. Actual undo/object
editing is a separate required task.

Malformed-prefix tests provide physical padding while reporting the shorter
valid buffer length to the real reader. This makes old overreads observable as
deterministic false acceptance, without relying on a crash. They reproduced
eight failures before required-prefix validation was added. The fifth-wall case
also provides extra destination height to contain the old misclassified stream
during RED. These checks preserve the existing short-group-tail behavior; they
do not establish complete optional-tail/path safety or sanitizer coverage.

Authored agreement is not original-game equivalence. Original loader comparisons,
full corpus accounting, checked-save recovery, actual undo, and sanitizer tests
remain required release evidence.
