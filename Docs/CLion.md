# CLion

Start Docker in Linux-container mode and pull
`ghcr.io/undos-project/userspace-base:latest`. In CLion's Toolchains settings,
create a Docker toolchain named `UnDOS SDK` with that image, container CMake and
Make, and `i686-elf-gcc` / `i686-elf-g++`.
Presets select an existing toolchain; they cannot create it.
Open any application directory with a `CMakeLists.txt`, enable `debug` or
`release`, and build its preset. Each application has a self-contained preset,
so CLion does not need to mount other directories.

The SDK at `/opt/undos-sdk` supplies application dependencies. No kernel,
ABI, or userspace-base checkout is required. Outputs are in the application's
`build/clion-<config>` directory. Do not run the i386 ELFs on the host.
Pull the image again to update the SDK; select an image digest in CLion for
reproducible builds. If the package is private, use `docker login ghcr.io` with
an account that has package read access.

Init also needs Fontloader's result header. It uses a sibling Fontloader if
present; otherwise, CMake downloads the locked userspace-initial-apps archive.
Standalone Init configuration needs GitHub network access. From `Init/`, run
`cmake -P cmake/UpdateDependencies.cmake`, review its lock, and reload CMake to
update that download. Set `UNDOS_FONTLOADER_SOURCE_DIR` for explicit local headers.
