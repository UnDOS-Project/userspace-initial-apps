#!/usr/bin/env python3
"""Build the system applications against an installed UnDOS SDK."""

import argparse
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parent
APPLICATIONS = {
    "Agetty": ("agetty.elf",),
    "Shell": ("sh.elf",),
    "Dmesg": ("dmesg.elf",),
    "Serlog": ("serlog.elf",),
    "Screenshot": ("scrnshot.elf",),
    "Krecv": ("krecv.elf",),
    "AudioEngine": ("audioen.elf",),
    "AudioTest": ("audtest.elf",),
    "Progman": ("progman.elf",),
    "Terminal": ("term.elf",),
    "Demo": ("demo.elf",),
    "GfxDibProbe": ("dibprobe.elf",),
    "CursorProbe": ("cursprob.elf",),
    "FileManager": ("winfile.elf",),
    "TaskManager": ("taskmgr.elf", "taskprobe.elf", "taskcap.elf"),
    "Init": ("init.elf", "initlib.so"),
    "Fontloader": ("fontload.elf",),
}
INSTALL_NAMES = {("TaskManager", "taskprobe.elf"): "taskprob.elf"}
RESOURCES = {
    "System/ek18.txt": ROOT / "Krecv/ek18/COPYING",
    "System/winlic.txt": ROOT / "FileManager/winfile/LICENSE",
    "System/PROGMAN.INI": ROOT / "Progman/PROGMAN.INI",
    "System/DISPLAY.CFG": ROOT / "Init/DISPLAY.CFG",
    "System/FONTS.INI": ROOT / "Init/FONTS.INI",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--build-root", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--config", default="Debug")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--cmake-arg", action="append", default=[])
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    sdk = args.sdk.resolve(strict=True)
    build = args.build_root.resolve()
    package = sdk / "share/cmake/UnDOS"
    files = {}
    for name, outputs in APPLICATIONS.items():
        directory = build / name / args.config
        subprocess.run([
            "cmake", "-S", str(ROOT / name), "-B", str(directory),
            f"-DCMAKE_BUILD_TYPE={args.config}",
            f"-DCMAKE_TOOLCHAIN_FILE={package / 'UnDOS-toolchain.cmake'}",
            f"-DUnDOS_DIR={package}",
            f"-DUNDOS_SDK_ROOT={sdk}",
            "-DFILEMANAGER_BUILD_WINFILE_PORT=ON",
            f"-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$<1:{directory}>",
            f"-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=$<1:{directory}>",
            *args.cmake_arg,
        ], check=True)
        subprocess.run([
            "cmake", "--build", str(directory), "--config", args.config,
            "--parallel", str(args.jobs),
        ], check=True)
        for filename in outputs:
            path = directory / filename
            if not path.is_file():
                raise RuntimeError(f"Missing application artifact: {path}")
            destination = "System/" + INSTALL_NAMES.get((name, filename), filename)
            if destination in files:
                raise RuntimeError(f"Duplicate application artifact: {destination}")
            files[destination] = str(path)
    for destination, path in RESOURCES.items():
        if not path.is_file():
            raise RuntimeError(f"Missing application resource: {path}")
        if destination in files:
            raise RuntimeError(f"Duplicate application artifact: {destination}")
        files[destination] = str(path)
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    args.manifest.write_text(json.dumps({"files": files}, indent=2) + "\n")


if __name__ == "__main__":
    main()
