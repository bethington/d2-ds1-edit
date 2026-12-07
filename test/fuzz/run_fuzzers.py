#!/usr/bin/env python3
"""
Run the libFuzzer harnesses in test/fuzz for a fixed time each.

Builds the seed corpora (make_seeds.py plus the authored decoder fixtures),
then runs every harness found in <build>/test/fuzz for --seconds. A harness
that crashes, trips a sanitizer, leaks, times out or runs out of memory
fails the run; libFuzzer writes the input that did it to
<out>/artifacts/<harness>/ (crash-*, leak-*, timeout-*, oom-*).

New inputs the fuzzers find go to <out>/corpus/<harness>/, which is reused
by the next run with the same --out.

Usage:
    python3 test/fuzz/run_fuzzers.py --build build-fuzz [--seconds 60]
        [--out build-fuzz/fuzz-run] [--only fuzz_ds1 fuzz_mpq]

To replay one input (a crash, or a regression case):
    build-fuzz/test/fuzz/fuzz_ds1 path/to/crash-...
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import make_seeds  # noqa: E402

DECODERS = ROOT / "test" / "equivalence" / "fixtures" / "decoders"
EXPORTS = ROOT / "test" / "equivalence" / "fixtures" / "exports"

# harness -> seed directories (beyond its own corpus directory)
SEEDS = {
    "fuzz_ds1": ["{seeds}/ds1"],
    "fuzz_dt1": ["{seeds}/dt1"],
    "fuzz_dcc": [str(DECODERS)],
    "fuzz_dc6": [str(DECODERS), str(EXPORTS), str(EXPORTS / "compose")],
    "fuzz_mpq": ["{seeds}/mpq"],
}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", type=Path, required=True, help="build tree configured "
                    "with -DDS1EDIT_ENABLE_FUZZING=ON and built with --target fuzzers")
    ap.add_argument("--seconds", type=int, default=60, help="time per harness")
    ap.add_argument("--out", type=Path, help="corpus/artifact directory "
                    "(default <build>/fuzz-run)")
    ap.add_argument("--only", nargs="*", help="harness names to run (default: all)")
    args = ap.parse_args()

    bin_dir = args.build / "test" / "fuzz"
    out = (args.out or args.build / "fuzz-run").resolve()
    seeds = out / "seeds"
    make_seeds.write_all(seeds)

    names = args.only or sorted(SEEDS)
    failed = []
    for name in names:
        exe = bin_dir / name
        if not exe.is_file():
            print(f"{name}: not built ({exe})", file=sys.stderr)
            failed.append(name)
            continue
        corpus = out / "corpus" / name
        artifacts = out / "artifacts" / name
        corpus.mkdir(parents=True, exist_ok=True)
        artifacts.mkdir(parents=True, exist_ok=True)
        cmd = [str(exe),
               f"-max_total_time={args.seconds}",
               "-timeout=10",           # one input taking longer is a finding
               "-rss_limit_mb=2048",    # so is one allocating past this
               "-close_fd_mask=1",      # the readers print progress on stdout
               "-print_final_stats=1",
               f"-artifact_prefix={artifacts}{os.sep}",
               str(corpus)]
        cmd += [s.format(seeds=seeds) for s in SEEDS.get(name, [])]
        env = dict(os.environ)
        env.setdefault("ASAN_OPTIONS", "detect_leaks=1:abort_on_error=0")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
        print(f"== {name} ({args.seconds} s)", flush=True)
        rc = subprocess.run(cmd, env=env).returncode
        found = sorted(p.name for p in artifacts.iterdir())
        if rc != 0 or found:
            print(f"{name}: FAILED (exit {rc}); inputs: {', '.join(found) or 'none'}",
                  file=sys.stderr)
            failed.append(name)
        else:
            print(f"{name}: ok", flush=True)

    if failed:
        print(f"failed: {' '.join(failed)}; reproducers under {out / 'artifacts'}",
              file=sys.stderr)
        return 1
    print("all harnesses ran clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
