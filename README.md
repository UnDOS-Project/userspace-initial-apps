# UnDOS userspace applications

This project contains the applications included with UnDOS. `build.py` builds
them against an installed UnDOS SDK and writes an artifact manifest.

Each application also has standalone [CLion Docker presets](Docs/CLion.md)
using the published SDK image.

To build with the published SDK image, run from the parent directory:

```sh
docker run --rm --pull always --network=none \
  --mount "type=bind,src=$(pwd -P),dst=/work" \
  -w /work ghcr.io/undos-project/userspace-base:latest sh -c '
    python3 userspace-apps/build.py --sdk /opt/undos-sdk \
      --build-root /work/build/apps --manifest /work/build/artifacts-Release.json \
      --config Release --jobs 4 &&
    python3 userspace-apps/package-release.py \
      /work/build/artifacts-Release.json /work/dist/userspace-apps.zip
  '
```

GitHub Actions uses `ghcr.io/undos-project/userspace-base:latest` without a
separate dependency token. If the image is private, grant the userspace-apps
repository Actions read access. Pull requests from forks require a public image.
Local builds also need registry read access.

Tag pushes publish `userspace-apps.zip`. Its `System/` directory contains the
compiled applications, shared library, runtime configuration files, and
licenses. Fonts referenced by `FONTS.INI` come from the image build and are not
in this archive. The SDK image and application revisions are not yet pinned.
