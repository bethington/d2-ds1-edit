# Vanilla 1.13c equivalence evidence

Portable contract tests use authored data. They establish validator/comparator
behavior and make no claim about an original-game function.

`scripts/equivalence/contracts.py` validates versioned baseline, contract, and
capture dictionaries. Each envelope's `digest` hashes canonical UTF-8 JSON with
only its own `digest` field omitted. Payload hashes retain every field. Duplicate
JSON keys and nonfinite numbers are rejected. A capture binds the baseline,
original binary hashes, contract, ABI recipe (through the contract), adapter,
UTC timestamp, evidence references, inputs, outputs, and stated limitations.

Contracts declare required output field names and finite input axes. An axis
with unknown values stays partial. A passing comparison describes only the
captured distinct inputs and independently measured axis values; it does not
establish all combinations or all possible inputs. Repeated identical inputs
do not increase distinct coverage. Return values and memory outputs are both
compared. The only normalization currently available is
`{"name": "mask_pointer_address", "path": "$.address"}`; it masks integer
addresses at that exact declared JSON path. Other output fields remain exact.

Candidate results contain vectors (`id`, `input`, `output`), `lane`, and
`provenance`: source-state and executable SHA-256, build configuration/compiler,
platform, and applicable package hashes. A missing candidate vector or output
fails comparison; unavailable/invalid reference metadata cannot pass.

```bash
python -m unittest discover -s test/python -p test_equivalence_contracts.py -v
python -m scripts.equivalence.compare --contract CONTRACT.json --baseline BASELINE.json --capture CAPTURE.json --actual ACTUAL.json --out tmp/comparison.json
```

The CLI returns 0 for bounded agreement, 1 for mismatch/partial coverage, and 2
for invalid or unavailable inputs. Original DLLs and bulk MPQ/artwork payloads
stay local. Live calls and reference captures require separately verified ABI,
original-byte identity, and state feasibility; no authored test substitutes for
that evidence.

## Local corpus manifest

```bash
python -m pip install -r test/equivalence/requirements-local.txt
python tools/d2mpq.py selfcheck --version PATH_TO_113C
python -m scripts.equivalence.baseline --game-dir PATH_TO_113C --out tmp/equivalence/vanilla-113c-baseline.json
```

Only the explicit original install is read. Archive resolution is patch, expansion,
base data, then character data. Paths use lower-case backslashes; no loose-file
overlay or repository asset cache participates. File hashes stream from the
original files, effective payloads use the corrected `tools/d2mpq.py` reader, and
DS1 dimensions/file dependencies and numbered table file columns are inventoried.
Supplementary virtual paths can be supplied in a UTF-8 file with `--extra-names`.
The generator writes hashes/metadata, without extracting artwork. Exit 1 retains
a partial manifest with unresolved names or enumeration limitations; it is not a
release pass. Listfile-derived enumeration never proves all possible MPQ members
have been named. The Game.exe version marker is identification metadata; exact
file hashes and live identity checks bind the baseline rather than the directory
label. The separate palette baseline below is scoped to authored inputs and is
not the full corpus manifest.
