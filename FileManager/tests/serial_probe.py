#!/usr/bin/env python3
"""Run the filesystem probe on a disposable copy of a serial-console HDD."""

import argparse
import os
from pathlib import Path
import select
import shutil
import struct
import subprocess
import tempfile
import time


def partition_offset(image):
    with image.open("rb") as source:
        mbr = source.read(512)
    if len(mbr) != 512 or mbr[510:512] != b"\x55\xaa":
        raise ValueError("Invalid MBR")
    partitions = [mbr[446 + i * 16:462 + i * 16] for i in range(4)]
    active = [entry for entry in partitions if entry[0] == 0x80]
    if len(active) != 1 or active[0][4] not in (0x04, 0x06, 0x0B, 0x0C, 0x0E):
        raise ValueError("Expected one active FAT partition")
    return struct.unpack_from("<I", active[0], 8)[0] * 512


def run(image):
    command = [
        "qemu-system-i386", "-machine", "isapc", "-cpu", "486", "-m", "32",
        "-device", "isa-serial,chardev=ser0",
        "-drive", f"file={image},format=raw,if=ide,index=0",
        "-chardev", "stdio,id=ser0,signal=off", "-monitor", "none",
        "-nodefaults", "-vga", "cirrus", "-display", "none", "-boot", "c",
    ]
    process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    sent = False
    result = None
    try:
        deadline = time.monotonic() + 45
        while time.monotonic() < deadline and process.poll() is None:
            if not select.select([process.stdout], [], [], 0.1)[0]:
                continue
            chunk = os.read(process.stdout.fileno(), 65536)
            if not chunk:
                break
            output.extend(chunk)
            if not sent and b"sh> " in output:
                process.stdin.write(b'run /System/fmprobe.elf alias\r')
                process.stdin.flush()
                sent = True
            for line in output.splitlines(keepends=True):
                if (line.endswith(b"\n") and
                        (b"FileManager probe: PASS" in line or b"FileManager probe: FAIL" in line)):
                    result = line.decode(errors="replace").strip()
                    break
            if result is not None:
                break
    finally:
        if process.poll() is None:
            process.terminate()
        process.wait(timeout=5)

    if result != "FileManager probe: PASS" or b"FileManager probe: alias checked" not in output:
        raise RuntimeError(output.decode(errors="replace")[-8000:])
    print(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    args = parser.parse_args()
    image = args.image.resolve(strict=True)
    probe = args.probe.resolve(strict=True)
    offset = partition_offset(image)
    with tempfile.TemporaryDirectory(prefix="undos-fat-probe-") as directory:
        candidate = Path(directory) / "hdd.img"
        shutil.copyfile(image, candidate)
        subprocess.run(["mcopy", "-o", "-i", f"{candidate}@@{offset}", str(probe),
                        "::/System/fmprobe.elf"], check=True)
        subprocess.run(["mmd", "-i", f"{candidate}@@{offset}", "::/LFN Handle Test"],
                       check=True)
        run(candidate)


if __name__ == "__main__":
    main()
