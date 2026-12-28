#include "kermit.hpp"

#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <undoscrt/stdio.h>
#include <userspace.h>

namespace {
bool write_all(HANDLE handle, const uint8_t *bytes, size_t count) {
  while (count) {
    uint32_t written = 0;
    if (UD_SYS_WriteV1(handle, bytes, static_cast<uint32_t>(count), &written) !=
            SyscallReturnCode_OKAY || !written || written > count) return false;
    bytes += written;
    count -= written;
  }
  return true;
}

class Streams final : public kermit::IO {
public:
  Streams(HANDLE input, HANDLE output, const char *directory)
      : input_(input), output_(output), directory_(directory) {}

  int read(uint8_t &byte) override {
    uint32_t size = 1;
    if (UD_SYS_ReadV1(input_, &byte, &size) != SyscallReturnCode_OKAY) return -1;
    return size ? 1 : 0;
  }

  bool send(const uint8_t *bytes, size_t size) override {
    return write_all(output_, bytes, size);
  }

  bool open(const char *name) override {
    const size_t length = strlen(directory_);
    const bool slash = directory_[length - 1] != '/';
    if (length + slash + strlen(name) >= sizeof(path_)) return false;
    memcpy(path_, directory_, length);
    size_t offset = length;
    if (slash) path_[offset++] = '/';
    strcpy(path_ + offset, name);
    return UD_SYS_OpenV1(path_, static_cast<FileOpenMode>(
        FileOpenMode_Write | FileOpenMode_Create | FileOpenMode_Exclusive | FileOpenMode_Delete),
        &file_) == SyscallReturnCode_OKAY;
  }

  bool write(const uint8_t *bytes, size_t size) override {
    return write_all(file_, bytes, size);
  }

  bool close(bool discard) override {
    const bool synced = discard || fsync(static_cast<int>(file_)) == 0;
    const bool removed = (discard || !synced)
        ? UD_SYS_DeleteFileByHandleV1(file_) == SyscallReturnCode_OKAY : true;
    const bool closed = UD_SYS_CloseV1(file_) == SyscallReturnCode_OKAY;
    if (!removed || !closed) cleanupFailed = true;
    return synced && closed && removed;
  }

  bool cleanupFailed = false;

private:
  HANDLE input_;
  HANDLE output_;
  HANDLE file_{};
  const char *directory_;
  char path_[256]{};
};
} // namespace

extern "C" int main(int argc, char **argv) {
  if (argc > 2 || (argc == 2 && argv[1][0] != '/')) {
    fputs("usage: krecv [ABSOLUTE-DIRECTORY]\n", stderr);
    return 1;
  }
  const char *directory = argc == 2 ? argv[1] : "/";
  HANDLE parent = 0;
  if (UD_SYS_OpenV1(directory, FileOpenMode_Read, &parent) != SyscallReturnCode_OKAY) {
    fputs("krecv: cannot open destination directory\n", stderr);
    return 1;
  }
  FileInformation information{};
  const bool isDirectory =
      UD_SYS_GetFileInformationV1(parent, &information) == SyscallReturnCode_OKAY &&
      (information.attributes & 16);
  const bool parentClosed = UD_SYS_CloseV1(parent) == SyscallReturnCode_OKAY;
  if (!isDirectory || !parentClosed) {
    fputs("krecv: cannot validate destination directory\n", stderr);
    return 1;
  }
  HANDLE input = 0, output = 0;
  if (crt_get_std_handle(StdHandleSelector_Stdin, &input) ||
      crt_get_std_handle(StdHandleSelector_Stdout, &output)) {
    (void) UD_SYS_PrintV1("krecv: standard streams are unavailable");
    return 1;
  }
  struct termios saved{};
  if (tcgetattr(static_cast<int>(input), &saved)) {
    fputs("krecv: input must be a TTY reader\n", stderr);
    return 1;
  }
  if (puts("krecv: ready for Kermit SEND (binary); Ctrl-C three times cancels.") == EOF)
    return 1;
  auto raw = saved;
  cfmakeraw(&raw);
  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 10;
  if (tcsetattr(static_cast<int>(input), TCSANOW, &raw)) {
    fputs("krecv: cannot set raw mode\n", stderr);
    return 1;
  }
  Streams streams(input, output, directory);
  kermit::Receiver receiver(streams);
  const bool received = receiver.run();
  const bool restored = tcsetattr(static_cast<int>(input), TCSAFLUSH, &saved) == 0;
  if (!restored) fputs("krecv: cannot restore terminal settings\n", stderr);
  if (!received) fprintf(stderr, "krecv: %s\n", receiver.error());
  if (streams.cleanupFailed)
    fputs("krecv: incomplete file remains; remove it before retrying\n", stderr);
  if (received && restored) {
    if (puts("krecv: receive complete") == EOF) return 1;
    return 0;
  }
  return 1;
}
