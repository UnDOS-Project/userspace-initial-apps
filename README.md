# UnDOS userspace applications

This project contains the applications included with UnDOS. `build.py` builds
them against an installed UnDOS SDK and writes an artifact manifest.

For the CI build, place `toolchain/`, `undos-abi/`, and `userspace-base/`
alongside this directory, then run:

```sh
bash ../toolchain/.github/actions/build-component/build.sh userspace-apps "$(cd .. && pwd -P)"
```

GitHub Actions needs the read-only `UNDOS_DEPENDENCY_TOKEN` secret for the
private dependencies. See the toolchain README for details.
