#include <userspace.h>
#include <string.h>

// serlog DEVICE: copies new kernel-log bytes to DEVICE about once a second.
// The kernel log only evicts old records from the front and appends new
// records at the end, so the new bytes are what follows the longest
// record-aligned overlap between the previous and the current snapshot.
namespace {
constexpr uint32_t kChunk = 256;
constexpr uint32_t kBufferSize = 64 * 1024;
constexpr uint32_t kPollMs = 1000;
constexpr int kMaxRestarts = 3;

uint8_t gBufferA[kBufferSize];
uint8_t gBufferB[kBufferSize];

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

// Reads the full retained log into `out`. Returns false when this cycle
// must be skipped (snapshot too large or a syscall error).
bool take_snapshot(uint8_t *out, uint32_t &outLength) {
  for (int attempt = 0; attempt <= kMaxRestarts; ++attempt) {
    const bool lastAttempt = attempt == kMaxRestarts;
    uint32_t position = 0;
    uint32_t expected = 0;
    bool first = true;
    bool restart = false;
    for (;;) {
      if (position == kBufferSize) {
        outLength = position;
        return true;
      }
      const uint32_t capacity =
          kBufferSize - position < kChunk ? kBufferSize - position : kChunk;
      uint32_t length = capacity;
      uint32_t required = 0;
      const auto status =
          UD_SYS_GetKernelLogSnapshotV1(position, out + position, &length, &required);
      if (status == SyscallReturnCode_RETRY) continue;
      if (status != SyscallReturnCode_OKAY || length > capacity) return false;
      if (required > kBufferSize) {
        if (lastAttempt) return false;
        restart = true;
        break;
      }
      if (first) {
        expected = required;
        first = false;
      } else if (required != expected && !lastAttempt) {
        restart = true;
        break;
      }
      if (!length) {
        outLength = position;
        return true;
      }
      position += length;
    }
    if (!restart) break;
  }
  return false;
}

// Returns the number of leading bytes of `current` that were already sent.
uint32_t overlap(const uint8_t *last, uint32_t lastLength, const uint8_t *current,
                 uint32_t currentLength) {
  uint32_t start = 0;
  while (start < lastLength) {
    const uint32_t size = lastLength - start;
    if (size <= currentLength && !memcmp(last + start, current, size)) return size;
    // Move to the start of the next record (just after the next CRLF).
    uint32_t next = start;
    while (next + 1 < lastLength && !(last[next] == '\r' && last[next + 1] == '\n')) ++next;
    if (next + 1 >= lastLength) break;
    start = next + 2;
  }
  return 0;
}
}// namespace

extern "C" int main(int argc, char **argv) {
  if (argc != 2) {
    (void) UD_SYS_PrintV1("usage: serlog DEVICE");
    return 1;
  }
  HANDLE device = 0;
  if (UD_SYS_OpenV1(argv[1], FileOpenMode_Write, &device) != SyscallReturnCode_OKAY) {
    (void) UD_SYS_PrintV1("serlog: cannot open device");
    return 1;
  }
  // No sleep syscall exists; a timed wait on an event that is never set
  // paces the polling.
  HANDLE tick = 0;
  if (UD_SYS_CreateEventV1(static_cast<EventFlags>(0), &tick) != SyscallReturnCode_OKAY) {
    (void) UD_SYS_PrintV1("serlog: cannot create pacing event");
    return 1;
  }

  uint8_t *last = gBufferA;
  uint8_t *current = gBufferB;
  uint32_t lastLength = 0;
  for (;;) {
    uint32_t currentLength = 0;
    if (take_snapshot(current, currentLength)) {
      const uint32_t sent = overlap(last, lastLength, current, currentLength);
      if (!write_all(device, current + sent, currentLength - sent)) {
        (void) UD_SYS_PrintV1("serlog: device write failed; stopping");
        return 1;
      }
      uint8_t *swap = last;
      last = current;
      current = swap;
      lastLength = currentLength;
    }
    if (UD_SYS_WaitForObjectV1(tick, kPollMs) != SyscallReturnCode_TIMEOUT) {
      (void) UD_SYS_PrintV1("serlog: cannot wait between polls; stopping");
      return 1;
    }
  }
}
