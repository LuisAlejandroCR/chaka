#!/usr/bin/env python3
"""build.py: compiles web/sim/car.cpp, with the real rule of QNX and the real rule of the wheels, to web/site/assets/car.wasm.
It also writes built.json: the mark of every file that went in and of what came out. web/test/drive.test.mjs fails when one of
them changed and this did not run again. Differs from make_clips.py, which makes the pictures of the small screen.

Usage:  python web/sim/build.py            needs the Zig of PyPI (python -m pip install ziglang), which brings clang
        python web/sim/build.py --check    compiles again and compares, without writing
"""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
CORE, GUARD = "firmware/lib/chaka_core", "qnx/takeover_guard"
CPP = ["web/sim/car.cpp"] + [f"{CORE}/{n}.cpp" for n in ("manual_drive", "motor_rule", "car_inputs", "takeover_frames", "remote_link")]
C = [f"{GUARD}/takeover_policy.c", f"{GUARD}/takeover_frames.c"]
HEADERS = [f"{CORE}/{n}.h" for n in ("manual_drive", "motor_rule", "car_inputs", "takeover_frames", "remote_link", "demo_frames", "chaka_wire")] + [
    f"{GUARD}/{n}.h" for n in ("takeover_policy", "takeover_frames", "takeover_limits")] + ["qnx/bridge/can_text.h"]
WASM, BUILT = ROOT / "web/site/assets/car.wasm", ROOT / "web/sim/built.json"
FLAGS = ["-target", "wasm32-wasi", "-Oz", "-DNDEBUG", "-Wall", "-Wextra", "-ffunction-sections", "-fdata-sections"]


def mark(path):
    """Of the text with Unix line ends, so that it is the same on every computer."""
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def compile_to(folder):
    zig, objects = [sys.executable, "-m", "ziglang"], []
    for source in C + CPP:
        out = folder / (source.replace("/", "_") + ".o")
        how = ["cc", "-std=c11"] if source.endswith(".c") else ["c++", "-std=c++17", "-fno-exceptions", "-fno-rtti", f"-I{CORE}"]
        subprocess.run([*zig, how[0], *how[1:], *FLAGS, "-c", source, "-o", str(out)], cwd=ROOT, check=True)
        objects.append(str(out))
    out = folder / "car.wasm"
    subprocess.run([*zig, "c++", "-target", "wasm32-wasi", "-mexec-model=reactor", "-Oz", "-s", "-Wl,--gc-sections", "-Wl,-z,stack-size=16384",
                    *objects, "-o", str(out)], cwd=ROOT, check=True)
    return out.read_bytes()


def main():
    with tempfile.TemporaryDirectory() as folder:
        wasm = compile_to(pathlib.Path(folder))
    if "--check" in sys.argv:
        same = wasm == WASM.read_bytes()
        print("car.wasm is what the sources give" if same else "FAIL: car.wasm is not what the sources give: run web/sim/build.py")
        return 0 if same else 1
    WASM.write_bytes(wasm)
    marks = {name: mark(ROOT / name) for name in sorted(CPP + C + HEADERS)}
    BUILT.write_text(json.dumps({"about": "built.json: what web/sim/build.py compiled, and what came out. Written by it.",
                                 "sources": marks, "wasm": hashlib.sha256(wasm).hexdigest()}, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"car.wasm: {len(wasm)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
