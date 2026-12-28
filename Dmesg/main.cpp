#include <undoscrt/stdio.h>
#include <userspace.h>
#include <string.h>

namespace {
constexpr uint32_t kChunk = 256;
constexpr uint32_t kPollMs = 250;

bool write_all(HANDLE handle, const uint8_t *data, uint32_t size) {
  uint32_t offset = 0;
  while (offset < size) {
    uint32_t transferred = 0;
    const auto status = UD_SYS_WriteV1(handle, data + offset, size - offset, &transferred);
    if (status != SyscallReturnCode_OKAY || !transferred || transferred > size - offset)
      return false;
    offset += transferred;
  }
  return true;
}

// Writes the retained log from `position` to its current end; returns false on
// an output error. `position` advances by the bytes written.
bool dump_from(HANDLE out, uint32_t &position) {
  uint8_t buffer[kChunk];
  for (;;) {
    uint32_t length = kChunk;
    uint32_t required = 0;
    const auto status = UD_SYS_GetKernelLogSnapshotV1(position, buffer, &length, &required);
    if (status == SyscallReturnCode_RETRY) continue;
    if (status != SyscallReturnCode_OKAY) return true;
    if (required < position) {
      // Older records were evicted; restart from the oldest retained byte.
      position = 0;
      continue;
    }
    if (!length) return true;
    if (!write_all(out, buffer, length)) return false;
    position += length;
  }
}
}// namespace

extern "C" int main(int argc, char **argv) {
  const bool follow = argc == 2 && !strcmp(argv[1], "-f");
  if (argc > 2 || (argc == 2 && !follow)) {
    crt_puts("usage: dmesg [-f]\n");
    return 1;
  }
  HANDLE out = 0;
  if (crt_get_std_handle(StdHandleSelector_Stdout, &out) != 0) return 1;

  uint32_t position = 0;
  if (!dump_from(out, position)) return 1;
  while (follow) {
    // No sleep syscall exists; a timed wait on a handle that never signals
    // paces the polling. Any result other than TIMEOUT stops following.
    if (UD_SYS_WaitForObjectV1(out, kPollMs) != SyscallReturnCode_TIMEOUT) {
      crt_puts("dmesg: cannot wait between polls; stopping\n");
      return 1;
    }
    if (!dump_from(out, position)) return 1;
  }
  return 0;
}
