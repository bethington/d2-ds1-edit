#!/usr/bin/env python3
"""Run the automated DS1Edit release checks that need Diablo II 1.13c.

    python scripts/run_release_checks.py --game-dir "C:\\path\\to\\1.13c"

Works on Windows, Linux and macOS; run it once on each. It is one file and can
be copied anywhere. It downloads the release candidate from GitHub (by default
the newest good build of main), checks out the matching source in its own
folder, runs the checks against the packaged editor and shows what the release
gate makes of each result. It changes nothing in your own clone or in the game
folder.

Needs: Python 3.9+, git, and the GitHub CLI (`gh auth login` done once).

What it runs
    corpus     every map in the game read, saved and read again    (Windows only)
    visual     six map renders against the reviewed images         (Windows only)
    live       the running game's own map loader, palette search, sprite
               decoder and table lookups
               (Windows only; needs a d2-fleet member, see --fleet-root)
    selftest   the packaged editor opens and draws real maps
    perf       map opening, map switching, decoding, export, shutdown

Close other programs first: perf measures time.
"""
import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = "bethington/d2-ds1-edit"
WINDOWS_GAME = r"F:\D2VersionChanger\VersionChanger\LoD\1.13c"
STEPS = ("corpus", "visual", "live", "selftest", "perf")
WINDOWS_ONLY = ("corpus", "visual", "live")
# Compared with recordings of the original: gate entry, file name, what, probe.
RECORDED = (
    ("decoders-113c", "decoders", "sprites", "test_visual_reference_probe"),
    ("visual-values-113c", "visual-values", "tiles and animation speeds", "test_lookup_reference_probe"),
)
ARCHIVES = ("patch_d2.mpq", "d2exp.mpq", "d2data.mpq", "d2char.mpq")

# Runs inside the candidate's checkout, with its own modules.
GATE_PY = r"""
import json, sys
from pathlib import Path
from scripts.equivalence import contracts as C, qualify as Q, release_record as RR
manifest = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
evidence, out = Path(sys.argv[2]), sys.argv[3]
plat = manifest["platform"]
cand = {"platforms": {plat: manifest}, "source": manifest["source"],
        "reference": RR.build_reference(".")}
profile = Q.load_profile("test/equivalence/profiles/release-core.json")
entries = {(e["id"], e["lane"]): e for e in Q.expand_profile(profile) if e["platform"] == plat}
rows = []
for f in sorted(evidence.glob("*.json")):
    case = C.load_json_object(f)
    entry = entries.get((case["id"], case["lane"]))
    if entry is None:
        rows.append({"id": case["id"], "codes": ["unknown_entry"], "why": ["not a required entry"]})
        continue
    why = Q._evaluate(entry, case, cand, [], [])
    rows.append({"id": case["id"], "codes": [r["code"] for r in why], "why": [r["detail"] for r in why]})
Path(out).write_text(json.dumps(rows, indent=1), encoding="utf-8")
"""


class Stop(Exception):
    """The checks can't start; the message says what to fix."""


def host():
    if os.name == "nt":
        return "windows-x86"
    return "macos-arm64" if platform.system() == "Darwin" else "linux-x86_64"


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class Runner:
    def __init__(self, logs):
        self.logs, self.n = logs, 0

    def __call__(self, title, cmd, cwd=None, show=False):
        """Run a command, keep its whole output in a log; (exit code, output)."""
        self.n += 1
        log = self.logs / ("%02d-%s.log" % (self.n, "".join(c if c.isalnum() else "-" for c in title)))
        print("  %s ..." % title, flush=True)
        t = time.time()
        env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUTF8="1")
        env.pop("PYTHONPATH", None)
        try:
            r = subprocess.run([str(c) for c in cmd], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            rc, text = r.returncode, r.stdout.decode("utf-8", "replace")
        except OSError as e:
            rc, text = 127, "cannot run %s: %s" % (cmd[0], e)
        log.write_text("$ %s\n%s\nexit %d\n" % (" ".join(map(str, cmd)), text, rc), encoding="utf-8")
        print("    %s, %.0f s" % ("ok" if rc == 0 else "exit %d, see %s" % (rc, log), time.time() - t),
              flush=True)
        if show or rc:
            for line in text.strip().splitlines()[-12:]:
                print("      " + line)
        return rc, text

    def need(self, title, cmd, hint, **kw):
        rc, text = self(title, cmd, **kw)
        if rc:
            raise Stop("%s failed. %s" % (title, hint))
        return text


def check_game(game):
    if not game.is_dir():
        raise Stop("Game folder not found: %s. Pass it with --game-dir." % game)
    have = {p.name.lower() for p in game.iterdir()}
    missing = [a for a in ARCHIVES if a not in have]
    if missing:
        raise Stop("%s is not a full Diablo II install: missing %s" % (game, ", ".join(missing)))


def newest_run(run):
    text = run.need("Find the newest candidate",
                    ["gh", "api", "repos/%s/actions/workflows/build.yml/runs?branch=main&event=push"
                     "&status=success&per_page=1" % REPO, "--jq", ".workflow_runs[0].id"],
                    "Install the GitHub CLI and run `gh auth login`, or pass --run-id.")
    return text.split()[-1]


def get_candidate(a, run, plat, work):
    """The candidate's manifest and package, checked against each other."""
    folder = Path(a.candidate_dir).resolve() if a.candidate_dir \
        else work / ("candidate-" + a.run_id) / plat
    name = "candidate-%s.json" % plat
    if not a.candidate_dir and not (folder / name).is_file():
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        run.need("Download the candidate",
                 ["gh", "run", "download", a.run_id, "-R", REPO, "-n", "candidate-" + plat, "-D", folder],
                 "Install the GitHub CLI and run `gh auth login`, or download candidate-%s from the "
                 "run's page, unzip it and pass --candidate-dir." % plat)
    if not (folder / name).is_file():
        raise Stop("%s is not in %s" % (name, folder))
    manifest = json.loads((folder / name).read_text(encoding="utf-8"))
    if a.run_id and manifest["candidate_run_id"] != a.run_id:
        raise Stop("That candidate is from run %s, not %s" % (manifest["candidate_run_id"], a.run_id))
    package = folder / manifest["package"]["name"]
    if not package.is_file() or sha256(package) != manifest["package"]["sha256"]:
        raise Stop("%s is missing or not the file CI built" % package)
    return manifest, folder / name, package


def get_probes(a, run, work):
    """The two test probes CI built; the gate accepts no others."""
    if a.probes_dir:
        return Path(a.probes_dir).resolve()
    folder = work / ("candidate-" + a.run_id) / "probes"
    if not folder.is_dir():
        rc, _ = run("Download the probes", ["gh", "run", "download", a.run_id, "-R", REPO, "-n",
                                            "probes-windows-x86", "-D", folder])
        if rc:
            shutil.rmtree(folder, ignore_errors=True)
    return folder


def get_source(a, run, manifest, work):
    commit = manifest["source"]["commit"]
    src = work / ("source-" + commit[:10])
    if not (src / "scripts").is_dir():
        shutil.rmtree(src, ignore_errors=True)
        run.need("Get the source", ["git", "clone", "--quiet", "-c", "core.autocrlf=false", "-c",
                                    "core.longpaths=true", "--no-checkout", a.source, src],
                 "Check that git can reach GitHub.")
        run.need("Check out the candidate's commit",
                 ["git", "-C", src, "checkout", "--quiet", "--detach", commit], "")
    return src


def get_python(run, src, work):
    """A private Python environment, so nothing is installed into yours."""
    venv = work / "venv"
    py = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    ready = venv / "ready"
    if not ready.is_file():
        shutil.rmtree(venv, ignore_errors=True)
        run.need("Create a Python environment", [sys.executable, "-m", "venv", venv],
                 "On Debian or Ubuntu, install python3-venv.")
        run.need("Install Python packages",
                 [py, "-m", "pip", "install", "--quiet", "--disable-pip-version-check",
                  "-r", src / "test/python/requirements.txt",
                  "-r", src / "test/equivalence/requirements-local.txt"], "Check the network.")
        ready.write_text("ok")
    return py


def corpus_baseline(a, run, py, src, game, out, notes):
    """The game-file manifest the reviewed images and the map list are tied to."""
    want = json.loads((src / "test/equivalence/profiles/visual-core.json")
                      .read_text(encoding="utf-8"))["baseline"]["digest"]
    made = []
    if a.baseline:
        made.append(Path(a.baseline).resolve())
    else:
        f = out / "baseline.json"
        names = ["--extra-names", Path(a.extra_names).resolve()] if a.extra_names \
            else ["--sibling-names"]
        rc, _ = run("Hash the game's files (slow)",
                    [py, "-m", "scripts.equivalence.baseline", "--game-dir", game,
                     "--out", f] + names, cwd=src)
        if not rc:
            made.append(f)
    if made and json.loads(made[0].read_text(encoding="utf-8")).get("digest") == want:
        return made[0]
    notes.append("corpus and visual: the game-file manifest is not the reviewed one. Either the game "
                 "folder is not plain 1.13c or the name list differs. If your clone still has "
                 "tmp/equivalence/baseline-corpus-113c.json, run again with --baseline <that file>")
    return None


def corpus(run, py, src, probes, manifest_path, base, game, out, evidence, notes):
    probe = probes / "test_ds1_reference_probe.exe"
    if not probe.is_file():
        notes.append("corpus: no test_ds1_reference_probe.exe in %s" % probes)
        return
    run("Read and save every map (slow)",
        [py, "-m", "scripts.equivalence.ds1_sweep", "--manifest", base, "--game-dir", game,
         "--probe", probe, "--out-dir", out / "sweep"], cwd=src)
    run("Turn the maps into results",
        [py, "-m", "scripts.equivalence.local_cases", "corpus", "--candidate", manifest_path,
         "--baseline", base, "--sweep", out / "sweep", "--out", out / "corpus-cases"], cwd=src)
    take(sorted((out / "corpus-cases").glob("*.json")), evidence, notes)


def visual(run, py, src, base, ci, exe, game, out, evidence, notes):
    run("Render the six maps",
        [py, "-m", "scripts.equivalence.render_cases", "run", "--profile",
         "test/equivalence/profiles/visual-core.json", "--baseline", base, "--candidate", exe,
         "--ci-evidence", ci, "--game-dir", game, "--out-dir", out / "visual"], cwd=src)
    take(sorted((out / "visual/cases").glob("*/case.json")), evidence, notes)


def live(a, run, py, src, probes, manifest_path, out, evidence, notes):
    if not (a.fleet_root and a.host and a.port and os.environ.get("D2FLEET_TOKEN")):
        notes.append("live: needs --fleet-root, --host, --port and the D2FLEET_TOKEN variable")
        return
    member = ["--fleet-root", Path(a.fleet_root).resolve(), "--host", a.host, "--port", a.port]
    identity = "test/equivalence/fixtures/palette-nearest-baseline.json"
    convert = [py, "-m", "scripts.equivalence.local_cases"]
    capture = out / "palette-capture.json"
    rc, _ = run("Ask the game for nearest colours",
                [py, "-m", "scripts.equivalence.capture_palette", "capture", "--contract",
                 "test/equivalence/contracts/palette-nearest-113c.json", "--baseline", identity,
                 "--inputs", "test/equivalence/fixtures/palette-nearest-inputs.json",
                 "--out", capture] + member, cwd=src)
    if not rc:
        run("Compare the colours",
            convert + ["replay", "--id", "palette-nearest-113c", "--candidate", manifest_path,
                       "--capture", capture, "--probe", probes / "test_palette_reference_probe.exe",
                       "--out", out / "live-cases"], cwd=src)
    for cid, slug, what, probe in RECORDED:
        if not (Path(src) / "test/equivalence/fixtures" / (slug + "-capture.json")).is_file():
            notes.append("live: %s has no recording in this build, so it is not checked. Make one "
                         "with scripts/equivalence/original_capture.py record" % cid)
            continue
        capture = out / (slug + "-capture.json")
        rc, _ = run("Ask the game for %s" % what,
                    [py, "-m", "scripts.equivalence.original_capture", "capture", "--id", cid,
                     "--out", capture] + member, cwd=src)
        if not rc:
            run("Compare %s" % what,
                convert + ["replay", "--id", cid, "--candidate", manifest_path, "--capture", capture,
                           "--probe", probes / (probe + ".exe"), "--out", out / "live-cases"], cwd=src)
    run("Load saved maps with the game's own loader",
        [py, "-m", "scripts.equivalence.ds1_reference", "--build-matrix", "--baseline", identity, "--probe",
         probes / "test_ds1_reference_probe.exe", "--out-dir", out / "loader"] + member, cwd=src)
    run("Turn the loader's answers into results",
        convert + ["ds1", "--candidate", manifest_path, "--loader", out / "loader",
                   "--out", out / "live-cases"], cwd=src)
    take(sorted((out / "live-cases").glob("*.json")), evidence, notes)


def selftest(run, py, src, plat, game, out, evidence, notes):
    run("Open and draw real maps",
        [py, "-m", "scripts.equivalence.native_smoke", "run", "--only", "selftest", "--platform", plat,
         "--extracted-root", out / "package/extracted", "--profile",
         "test/equivalence/profiles/native-core.json", "--game-install", game,
         "--out-dir", out / "selftest"], cwd=src)
    take(sorted((out / "selftest/results").glob("*.json")), evidence, notes)


def perf(run, py, src, manifest_path, exe, game, out, evidence, notes):
    # A second copy: the self-test needs the extraction as it was shipped.
    env = out / "perf-editor"
    shutil.copytree(exe.parent, env, symlinks=True)
    ini = "d2_install = %s\nuse_pd2 = no\nfull_screen = NO\n" % game
    for name in ("Ds1edit.ini", "ds1edit.ini"):     # the tools' spelling, on case-sensitive disks
        (env / name).write_text(ini, encoding="utf-8")
    exe = env / exe.name
    run("Time opening, decoding and export",
        [py, "-m", "scripts.equivalence.benchmarks", "run", "--profile",
         "test/equivalence/profiles/performance-core.json", "--env-dir", env, "--exe", exe,
         "--out-dir", out / "perf"], cwd=src)
    common = ["--exe", exe, "--game-dir", game, "--offscreen", "--out-dir"]
    run("Time frames and shutdown", [py, "scripts/perf/fps_test.py"] + common + [out / "fps"], cwd=src)
    run("Time map switching", [py, "scripts/perf/switch_test.py"] + common + [out / "switch"], cwd=src)
    cmd = [py, "-m", "scripts.equivalence.perf_cases", "--manifest", manifest_path,
           "--records", out / "perf", "--out", out / "perf-cases"]
    for flag, folder in (("--fps-summary", "fps"), ("--switch-summary", "switch")):
        if (out / folder / "summary.json").is_file():
            cmd += [flag, out / folder / "summary.json"]
        else:
            notes.append("perf: the %s test produced no summary" % folder)
    run("Turn the timings into results", cmd, cwd=src)
    take(sorted((out / "perf-cases").glob("*.json")), evidence, notes)


def take(files, evidence, notes):
    """Copy results that ran, failures included. One that never ran is left
    out, so the gate sees it as missing and it can still be waived."""
    if not files:
        notes.append("a step wrote no results; see its log above")
    for f in files:
        case = json.loads(f.read_text(encoding="utf-8"))
        if case["status"] in ("not_run", "unavailable"):
            why = "; ".join(str(x.get("detail") or x.get("message") or x.get("path") or x.get("kind"))
                            for x in case["failures"][:3])
            notes.append("%s did not run: %s" % (case["id"], why or case["status"]))
        else:
            shutil.copy2(f, evidence / ("%s.%s.json" % (case["id"], case["platform"])))


def report(rows, notes, evidence):
    print("\nResults, as the release gate reads them")
    bad = 0
    for r in rows:
        if not r["codes"]:
            word = "PASS"
        elif r["codes"] == ["unreviewed_performance"]:
            word = "REVIEW"
        else:
            word, bad = "FAIL", bad + 1
        print("  %-7s %s" % (word, r["id"]))
        if word == "FAIL":
            for w in r["why"][:3]:
                print("            " + w)
    if any(r["codes"] == ["unreviewed_performance"] for r in rows):
        print("  REVIEW: it ran fine, but there is an older timing to compare with, so the gate wants "
              "your sign-off.")
    for n in notes:
        print("  NOT RUN  " + n)
    print("\nEvidence for the release record: %s" % evidence)
    return 1 if bad or notes or not rows else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", default=WINDOWS_GAME if os.name == "nt" else None,
                    help="vanilla 1.13c folder" + (" (default %(default)s)" if os.name == "nt" else ""))
    ap.add_argument("--only", action="append", choices=STEPS, help="run only this step; repeatable")
    ap.add_argument("--work-dir", default="ds1edit-release-checks", help="default: ./%(default)s")
    ap.add_argument("--run-id", help="the candidate's Build & Test run "
                    "(default: the newest good one on main)")
    ap.add_argument("--candidate-dir", help="an already downloaded and unzipped candidate artifact")
    ap.add_argument("--probes-dir", help="an already downloaded and unzipped probes-windows-x86 artifact")
    ap.add_argument("--baseline", help="an existing baseline-corpus-113c.json, for corpus and visual")
    ap.add_argument("--extra-names", help="an existing extra-names-113c.txt, for corpus and visual")
    ap.add_argument("--fleet-root", help="d2-fleet checkout, for live (token in D2FLEET_TOKEN)")
    ap.add_argument("--host", help="the 1.13c member, for live")
    ap.add_argument("--port", help="the member's port, for live")
    ap.add_argument("--source", default="https://github.com/%s.git" % REPO, help="where to clone from")
    a = ap.parse_args()
    if not a.game_dir:
        ap.error("--game-dir is required")
    plat, notes = host(), []
    steps = [s for s in STEPS if s in (a.only or STEPS)]
    if plat != "windows-x86":
        steps = [s for s in steps if s not in WINDOWS_ONLY]
    elif not a.only and not a.fleet_root:
        steps.remove("live")
    if not steps:
        print("Those steps run on Windows only.", file=sys.stderr)
        return 2
    game, work = Path(a.game_dir).resolve(), Path(a.work_dir).resolve()
    out = work / ("run-" + time.strftime("%Y%m%d-%H%M%S"))
    while out.exists():     # another run started in the same second
        time.sleep(1)
        out = work / ("run-" + time.strftime("%Y%m%d-%H%M%S"))
    evidence = out / "evidence"
    try:
        check_game(game)
        evidence.mkdir(parents=True)
        (out / "logs").mkdir()
        run = Runner(out / "logs")
        if not a.run_id and not a.candidate_dir:
            a.run_id = newest_run(run)
        manifest, manifest_path, package = get_candidate(a, run, plat, work)
        a.run_id, version = manifest["candidate_run_id"], package.name.split("-")[1]
        print("DS1Edit %s from run %s on %s: %s" % (version, a.run_id, plat, ", ".join(steps)))
        src = get_source(a, run, manifest, work)
        py = get_python(run, src, work)
        digest = run.need("Check the source matches the candidate",
                          [py, "-c", "from scripts.equivalence import qualify as Q; "
                                     "print(Q.source_state_digest('.'))"], "", cwd=src).split()[-1]
        if digest != manifest["source"]["source_state_digest"]:
            raise Stop("The source in %s was changed. Delete that folder and run again." % src)
        run.need("Inspect and extract the package",
                 [py, "-m", "scripts.equivalence.package_check", "--archive", package, "--platform", plat,
                  "--version", version, "--out-dir", out / "package"], "", cwd=src)
        name = "ds1edit.exe" if os.name == "nt" else "ds1edit"
        exes = [p for p in (out / "package/extracted").glob("*/" + name) if p.is_file()]
        if len(exes) != 1:
            raise Stop("No single %s in the package" % name)
        base = probes = None
        if set(steps) & {"corpus", "live"}:
            probes = get_probes(a, run, work)
        if set(steps) & {"corpus", "visual"}:
            base = corpus_baseline(a, run, py, src, game, out, notes)
            if base is None:
                steps = [s for s in steps if s not in ("corpus", "visual")]
        ci = manifest_path.parent / "evidence" / ("ci-%s.json" % plat)
        jobs = {"corpus": lambda: corpus(run, py, src, probes, manifest_path, base, game, out,
                                          evidence, notes),
                "visual": lambda: visual(run, py, src, base, ci, exes[0], game, out, evidence, notes),
                "live": lambda: live(a, run, py, src, probes, manifest_path, out, evidence,
                                      notes),
                "selftest": lambda: selftest(run, py, src, plat, game, out, evidence, notes),
                "perf": lambda: perf(run, py, src, manifest_path, exes[0], game, out, evidence, notes)}
        for s in steps:
            print("\n%s" % s)
            try:
                jobs[s]()
            except (OSError, ValueError, KeyError) as e:     # the other steps still run
                notes.append("%s stopped: %s: %s" % (s, type(e).__name__, e))
        print()
        run.need("Ask the release gate", [py, "-c", GATE_PY, manifest_path, evidence, out / "gate.json"],
                 "", cwd=src)
        return report(json.loads((out / "gate.json").read_text(encoding="utf-8")), notes, evidence)
    except Stop as e:
        print("\nStopped: %s" % e, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print("\nCancelled.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
