#!/usr/bin/env python3
"""Package application manifest entries for deployment."""

import argparse
import json
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    files = json.loads(args.manifest.read_text())["files"]
    if not files:
        raise ValueError("The application manifest is empty")
    for destination, source in files.items():
        name = PurePosixPath(destination)
        if (name.is_absolute() or ".." in name.parts or len(name.parts) < 2
                or name.parts[0] != "System"):
            raise ValueError(f"Invalid application destination: {destination}")
        path = Path(source)
        if not path.is_file():
            raise ValueError(f"Missing application artifact: {source}")
        if name.suffix.lower() in (".elf", ".so"):
            with path.open("rb") as image:
                if image.read(4) != b"\x7fELF":
                    raise ValueError(f"Not an ELF image: {source}")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(args.output, "w", compression=ZIP_DEFLATED) as archive:
        for destination, source in files.items():
            archive.write(source, destination)


if __name__ == "__main__":
    main()
