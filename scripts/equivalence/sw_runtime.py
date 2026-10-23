"""Private, windowed-only runtimes for the software-renderer lanes.

Each lane runs the editor from a directory it owns: the candidate executable
and the shared libraries beside it, the repository's assets/ (without cached
palettes and colour maps, and without the extracted assets/tiles -- the editor
reads DS1s from the archives first), and an owned Ds1edit.ini. That INI always
says full_screen = NO: these lanes never open a fullscreen window, and
assert_windowed() refuses any INI that could. It also says use_pd2 = no unless
the caller asks for Project Diablo 2, so an owned runtime never auto-detects a
mod install on the machine.

Game data comes from the vanilla 1.13c install (DEFAULT_GAME_DIR) or the one
the caller names; without it only the INI and copy logic run, which is what
test/python/test_sw_runtime.py covers. Local lane only.

    python -m scripts.equivalence.sw_runtime smoke --exe bin/ds1edit.exe \\
        --renderer software --map act1_town --frames 120 --out-dir tmp/sw-smoke
    python -m scripts.equivalence.sw_runtime headless --exe bin/ds1edit.exe \\
        --renderer software --map act1_town --zoom 1:1 --out-dir tmp/sw-headless
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GAME_DIR = Path(r"F:\D2VersionChanger\VersionChanger\LoD\1.13c")
INI_NAME = "Ds1edit.ini"          # src/config.h DS1EDIT_INI_NAME; case matters on Linux
ARCHIVES = (("patch_d2", "patch_d2.mpq"), ("d2exp", "d2exp.mpq"),
            ("d2data", "d2data.mpq"), ("d2char", "d2char.mpq"))
RENDERERS = ("gpu", "software", "auto")
DEVICES = ("native", "llvmpipe", "warp")
DEVICE_PATTERNS = {"native": None,
                   "llvmpipe": re.compile(r"llvmpipe"),
                   "warp": re.compile(r"Basic Render|WARP")}
ZOOMS = ("2:1", "1:1", "1:2", "1:4", "1:8", "1:16")
USE_PD2 = ("no", "yes", "auto")
RENDERER_LINE = re.compile(r'^renderer: (\w+) \(renderer = (\w+), device "([^"]*)"\)', re.M)
ASSET_IGNORE = shutil.ignore_patterns("pal*.bin", "cmap*.bin", "version", "tiles")
LIB_SUFFIXES = (".dll", ".so", ".dylib")


class RuntimeSetupError(Exception):
    """The runtime could not be built as asked (never a product verdict)."""


def suppress_error_dialogs() -> None:
    """SetErrorMode(0x8003) so a missing DLL or a fault is an exit code (Windows)."""
    if os.name == "nt":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)


def find_archives(game_dir) -> dict:
    """{slot: path} for the vanilla archives present in game_dir, any case."""
    if game_dir is None or not Path(game_dir).is_dir():
        return {}
    names = {p.name.lower(): p for p in Path(game_dir).iterdir() if p.is_file()}
    return {slot: str(names[fname]) for slot, fname in ARCHIVES if fname in names}


def ini_text(*, archives: dict, renderer: str, zoom: str = "1:1", width: int = 1280,
             height: int = 720, gamma: str = "1.30", use_pd2: str = "no") -> str:
    if renderer not in RENDERERS:
        raise RuntimeSetupError(f"renderer must be one of {RENDERERS}, not {renderer!r}")
    if zoom not in ZOOMS:
        raise RuntimeSetupError(f"zoom must be one of {ZOOMS}, not {zoom!r}")
    if use_pd2 not in USE_PD2:
        raise RuntimeSetupError(f"use_pd2 must be one of {USE_PD2}, not {use_pd2!r}")
    lines = [f"{slot} = {archives.get(slot, '')}" for slot, _ in ARCHIVES]
    lines += ["mod_dir =",
              "pd2_dir =",
              f"use_pd2 = {use_pd2}",
              "upscale_enabled = NO",
              "full_screen = NO",
              f"screen_width = {int(width)}",
              f"screen_height = {int(height)}",
              f"renderer = {renderer}",
              f"gamma_correction = {gamma}",
              f"default_zoom = {zoom}",
              "mouse_edge_scroll = NO",
              "only_normal_type2 = YES",
              "always_max_layers = YES",
              "workspace_enable = NO"]
    return "\n".join(lines) + "\n"


def assert_windowed(text: str) -> None:
    values = re.findall(r"^\s*full_screen\s*=[ \t]*(\S*)", text, re.M | re.I)
    if not values or any(v.upper() != "NO" for v in values):
        raise RuntimeSetupError("refusing to write an INI without full_screen = NO")


def build(runtime, exe, ini: str, *, device: str = "native", soft_gl_dir=None,
          assets_dir=REPO_ROOT / "assets") -> tuple:
    """Create `runtime` from scratch. Returns (exe in the runtime, environment)."""
    assert_windowed(ini)
    if device not in DEVICES:
        raise RuntimeSetupError(f"device must be one of {DEVICES}, not {device!r}")
    exe, runtime, assets_dir = Path(exe), Path(runtime), Path(assets_dir)
    if not exe.is_file():
        raise RuntimeSetupError(f"executable not found: {exe}")
    if not assets_dir.is_dir():
        raise RuntimeSetupError(f"assets directory not found: {assets_dir}")
    if device != "native" and os.name == "nt":
        if soft_gl_dir is None or not (Path(soft_gl_dir) / "opengl32.dll").is_file():
            raise RuntimeSetupError(f"device {device} needs --soft-gl-dir holding Mesa's "
                                    "opengl32.dll (mesa-dist-win, x86 build)")

    if runtime.exists():
        shutil.rmtree(runtime)
    runtime.mkdir(parents=True)
    shutil.copy2(exe, runtime / exe.name)
    for f in exe.parent.iterdir():
        if f.is_file() and f.suffix.lower() in LIB_SUFFIXES:
            shutil.copy2(f, runtime / f.name)
    shutil.copytree(assets_dir, runtime / "assets", ignore=ASSET_IGNORE)
    (runtime / "appdata").mkdir()

    env = dict(os.environ)
    for k in ("APPDATA", "XDG_CONFIG_HOME", "HOME"):
        env[k] = str(runtime / "appdata")
    if device == "native":
        cfg = exe.parent / "allegro5.cfg"
        if cfg.is_file():
            shutil.copy2(cfg, runtime / "allegro5.cfg")
    else:
        (runtime / "allegro5.cfg").write_text("[graphics]\ndriver=opengl\n", encoding="ascii")
        if os.name == "nt":
            for f in Path(soft_gl_dir).iterdir():
                if f.is_file() and f.suffix.lower() == ".dll":
                    shutil.copy2(f, runtime / f.name)
        else:
            env["LIBGL_ALWAYS_SOFTWARE"] = "1"
        if device == "llvmpipe":
            env["GALLIUM_DRIVER"] = "llvmpipe"
        else:
            env["GALLIUM_DRIVER"] = "d3d12"
            env["MESA_D3D12_DEFAULT_ADAPTER_NAME"] = "Microsoft Basic Render Driver"
    (runtime / INI_NAME).write_text(ini, encoding="ascii")
    return runtime / exe.name, env


def first_map_entry(map_name: str, assets_dir=REPO_ROOT / "assets") -> tuple:
    ini = Path(assets_dir) / f"{map_name}.ini"
    for line in ini.read_text(errors="replace").splitlines():
        line = line.strip()
        if line and not line.startswith(("#", ";")):
            a, b, path = line.split(None, 2)
            return a, b, path.strip()
    raise RuntimeSetupError(f"{ini} has no entries")


def selftest_args(map_name: str, frames: int, shot, *, indices=None, deterministic=False,
                  uncapped=False, zoom=None) -> list:
    args = [f"assets/{map_name}.ini", f"--selftest={int(frames)}", f"--selftest-shot={shot}"]
    if indices:
        args.append(f"--selftest-indices={indices}")
    if deterministic:
        args.append("--deterministic")
    if uncapped:
        args.append("--uncapped")
    if zoom:
        args.append(f"--zoom={zoom}")
    return args


def headless_args(map_name: str, zoom: str, out_image, *, indices=None,
                  assets_dir=REPO_ROOT / "assets") -> list:
    a, b, ds1 = first_map_entry(map_name, assets_dir)
    args = [ds1, a, b, f"--zoom={zoom}", "--headless", str(out_image)]
    if indices:
        args.append(f"--headless-indices={indices}")
    return args


def run(exe, runtime, args: list, env: dict, timeout_s: float = 600.0):
    suppress_error_dialogs()
    return subprocess.run([str(exe), *[str(a) for a in args]], cwd=str(runtime), env=env,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace", timeout=timeout_s)


def parse_renderer(text: str) -> Optional[dict]:
    m = RENDERER_LINE.search(text or "")
    if not m:
        return None
    return {"active": m.group(1), "setting": m.group(2), "device": m.group(3)}


def device_ok(device: str, info: Optional[dict]) -> tuple:
    pattern = DEVICE_PATTERNS.get(device)
    if pattern is None:
        return True, "native device"
    if info is None:
        return False, "no renderer line, so the bound device could not be confirmed"
    if not pattern.search(info["device"]):
        return False, f"asked for {device}, the display bound {info['device']!r}"
    return True, info["device"]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("smoke", "headless"):
        p = sub.add_parser(name)
        p.add_argument("--exe", type=Path, required=True)
        p.add_argument("--game-dir", type=Path, default=DEFAULT_GAME_DIR)
        p.add_argument("--renderer", choices=RENDERERS, default="software")
        p.add_argument("--map", default="act1_town")
        p.add_argument("--zoom", choices=ZOOMS, default="1:1")
        p.add_argument("--device", choices=DEVICES, default="native")
        p.add_argument("--soft-gl-dir", type=Path)
        p.add_argument("--out-dir", type=Path, required=True)
        if name == "smoke":
            p.add_argument("--frames", type=int, default=120)
    args = ap.parse_args(argv)

    archives = find_archives(args.game_dir)
    if len(archives) != len(ARCHIVES):
        print(f"sw_runtime: game data unavailable in {args.game_dir} "
              f"(found {sorted(archives)})", file=sys.stderr)
        return 2
    out = args.out_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    try:
        exe, env = build(out / "runtime", args.exe,
                         ini_text(archives=archives, renderer=args.renderer, zoom=args.zoom),
                         device=args.device, soft_gl_dir=args.soft_gl_dir)
    except RuntimeSetupError as exc:
        print(f"sw_runtime: {exc}", file=sys.stderr)
        return 2

    sw_mode = args.renderer == "software"
    if args.cmd == "smoke":
        cmd = selftest_args(args.map, args.frames, out / "shot.png",
                            indices=(out / "frame.idx") if sw_mode else None)
    else:
        cmd = headless_args(args.map, args.zoom, out / "map.bmp",
                            indices=(out / "map.idx") if sw_mode else None)
    proc = run(exe, out / "runtime", cmd, env)
    sys.stdout.write(proc.stdout)
    info = parse_renderer(proc.stdout)
    dev_ok, why = device_ok(args.device, info)
    print(f"sw_runtime: exit {proc.returncode}; renderer {info}; device check: {why}")
    if proc.returncode != 0 or not dev_ok:
        return 1
    if args.renderer != "auto" and (info is None or info["active"] != args.renderer):
        print("sw_runtime: the editor did not run the requested renderer")
        return 1
    return 0


if __name__ == "__main__":  # pragma: no cover
    sys.exit(main())
