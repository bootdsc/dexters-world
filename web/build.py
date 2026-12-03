"""Builds the browser version of Dexter's World into web/dist/index.html.

One self-contained page: the game compiled to WebAssembly from the same
sources the Cardputer builds, with web/hal_web.cpp as the board. Emscripten is
the one in D:\\GLM\\.tools\\emsdk; its temp files stay on D:.

    python web/build.py           optimised build
    python web/build.py --debug   assertions on, no optimisation

Each run also builds dev/web-test/index.html: the same game with two test
hooks (main_web.cpp, DW_WEB_TEST) for web/test_web.mjs. That page is never
handed out; web/dist is.
"""
import os
import subprocess
import sys
from pathlib import Path

sys.stdout.reconfigure(encoding="utf-8")

ROOT = Path(__file__).resolve().parent.parent
WEB = ROOT / "web"
SRC = ROOT / "src"
EMSDK = Path(r"D:\GLM\.tools\emsdk")
EMCC = EMSDK / "upstream" / "emscripten" / "em++.exe"
TMP = Path(r"D:\GLM\.cache\emtmp")

# The game's own sources: everything the board builds except the board, the
# Arduino entry point and the dev-build instruments.
GAME = [
    "world.cpp", "raycast.cpp", "game.cpp", "scene.cpp", "ui.cpp", "sfx.cpp", "app.cpp",
    "hud.cpp", "console.cpp", "console_cmds.cpp",
    "render/shade.cpp", "render/draw2d.cpp", "render/world_pass.cpp", "render/sky.cpp",
    "render/sprites.cpp", "render/particles.cpp", "render/hand.cpp", "render/frame.cpp",
    "console_view.cpp", "touchpad.cpp",
]


def build(out: Path, debug: bool, test: bool) -> int:
    out.parent.mkdir(parents=True, exist_ok=True)
    TMP.mkdir(parents=True, exist_ok=True)

    env = dict(os.environ)
    env["TEMP"] = env["TMP"] = str(TMP)
    env["EMSDK"] = str(EMSDK)
    env["EM_CONFIG"] = str(EMSDK / ".emscripten")
    env["EM_CACHE"] = str(EMSDK / "upstream" / "emscripten" / "cache")

    opt = ["-O0", "-g", "-sASSERTIONS=2"] if debug else ["-O3", "-flto"]
    cmd = [
        str(EMCC), "-std=gnu++17", "-Wall", "-Wno-unused-function",
        # As the board's src/ flags: the raycast and span loops are the frame.
        "-ffast-math",
        # Twice the board's pixels in each axis (work list B3): the same view,
        # sharper. raycast.h VIEW_SCALE.
        "-DDW_WEB", "-DDW_VIEW_SCALE=2", "-DDW_XSHIFT=0", "-DDW_FIELDS=0", *(["-DDW_WEB_TEST"] if test else []),
        # The player's own pictures (render.h). The world hangs 16 frames at
        # once, but each frame hung takes the next picture (game.h frameSeq),
        # so 64 lets a folder of photos come round in turn: 64 x 12 KB, 768 KB
        # of the 32 MB heap.
        "-DDW_PICTURE_SLOTS=64",
        f"-I{SRC}", f"-I{WEB / 'stubs'}", f"-I{ROOT / 'test' / 'stubs'}",
        *opt,
        *[str(SRC / f) for f in GAME],
        str(WEB / "hal_web.cpp"), str(WEB / "main_web.cpp"),
        "--shell-file", str(WEB / "shell.html"),
        "-sSINGLE_FILE=1", "-sENVIRONMENT=web", "-sFILESYSTEM=0",
        "-sINITIAL_MEMORY=33554432", "-sSTACK_SIZE=1048576",
        "-sEXPORTED_FUNCTIONS=_main,_dw_key,_dw_release_all,_dw_tap,_dw_type,_dw_console_open,"
        "_dw_picture_side,_dw_picture_slots,_dw_pictures_picked,"
        # live play on the PC: tools/live/live.js
        "_dw_exec,_dw_snapshot,_dw_restore,_malloc,_free",
        "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,stringToNewUTF8",
        "-o", str(out),
    ]
    print("building", out.relative_to(ROOT), "(debug)" if debug else "")
    r = subprocess.run(cmd, cwd=ROOT, env=env)
    if r.returncode != 0:
        print("BUILD FAIL", out.relative_to(ROOT))
        return 1
    print(f"BUILD OK {out.relative_to(ROOT)} {out.stat().st_size:,} bytes")
    return 0


def main() -> int:
    debug = "--debug" in sys.argv
    rc = build(WEB / "dist" / "index.html", debug, False)
    if rc == 0:
        rc = build(ROOT / "dev" / "web-test" / "index.html", debug, True)
    return rc


if __name__ == "__main__":
    sys.exit(main())
