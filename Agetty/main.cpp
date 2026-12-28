#include <undoscrt/stdio.h>
#include <termios.h>
#include <userspace.h>

namespace {
void log(const char *message) {
  (void) UD_SYS_PrintV1(message);
}

bool write_all(HANDLE handle, const char *text) {
  size_t remaining = 0;
  while (text[remaining]) ++remaining;
  size_t offset = 0;
  while (offset < remaining) {
    uint32_t transferred = 0;
    const auto size = static_cast<uint32_t>(remaining - offset);
    const auto status = UD_SYS_WriteV1(
        handle, reinterpret_cast<const uint8_t *>(text + offset), size,
        &transferred);
    if (status != SyscallReturnCode_OKAY || !transferred || transferred > size)
      return false;
    offset += transferred;
  }
  return true;
}
} // namespace

extern "C" int main(int argc, char **argv) {
  if (argc != 3) {
    log("agetty: usage: agetty DEVICE SHELL");
    return 1;
  }

  HANDLE device = 0;
  const auto mode = static_cast<FileOpenMode>(
      FileOpenMode_Read | FileOpenMode_Write);
  if (UD_SYS_OpenV1(argv[1], mode, &device) !=
      SyscallReturnCode_OKAY) {
    log("agetty: cannot open serial device");
    return 1;
  }

  HANDLE source = 0;
  HANDLE sink = 0;
  if (UD_SYS_AttachDeviceV1(device, &source, &sink) != SyscallReturnCode_OKAY) {
    log("agetty: cannot attach TTY to serial device");
    (void) UD_SYS_CloseV1(device);
    return 1;
  }
  (void) UD_SYS_CloseV1(device);

  struct termios attributes{};
  if (tcgetattr(static_cast<int>(sink), &attributes) ||
      cfsetispeed(&attributes, B115200) ||
      cfsetospeed(&attributes, B115200)) {
    log("agetty: cannot query terminal configuration");
    return 1;
  }
  attributes.c_iflag = ICRNL;
  attributes.c_oflag = OPOST | ONLCR;
  attributes.c_cflag = CS8 | CREAD;
  attributes.c_lflag = ICANON | ISIG | ECHO | ECHOE | ECHOK | ECHONL |
                       IEXTEN;
  attributes.c_cc[VEOF] = 0x04;
  attributes.c_cc[VEOL] = 0;
  attributes.c_cc[VERASE] = 0x7f;
  attributes.c_cc[VKILL] = 0x15;
  attributes.c_cc[VINTR] = 0x03;
  attributes.c_cc[VQUIT] = 0x1c;
  attributes.c_cc[VSTART] = 0x11;
  attributes.c_cc[VSTOP] = 0x13;
  attributes.c_cc[VMIN] = 1;
  attributes.c_cc[VTIME] = 0;
  if (tcsetattr(static_cast<int>(sink), TCSAFLUSH, &attributes)) {
    log("agetty: cannot configure terminal");
    return 1;
  }

  for (;;) {
    HANDLE reader = 0;
    if (UD_SYS_CreateReaderV1(sink, &reader) != SyscallReturnCode_OKAY) {
      log("agetty: cannot create terminal input reader");
      return 1;
    }
    if (!write_all(sink, "UnDOS serial login\n")) {
      log("agetty: terminal output failed");
      (void) UD_SYS_CloseV1(reader);
      return 1;
    }

    const uint32_t launchHandles[] = {
        static_cast<uint32_t>(reader),
        static_cast<uint32_t>(sink),
        static_cast<uint32_t>(sink),
    };
    HANDLE shell = 0;
    const auto created = UD_SYS_CreateProcessV1(
        argv[2], "", ProcessFlags_None, launchHandles, 3, &shell);
    (void) UD_SYS_CloseV1(reader);
    if (created != SyscallReturnCode_OKAY) {
      log("agetty: cannot start shell");
      return 1;
    }

    uint32_t exitCode = 0;
    const auto waited =
        UD_SYS_WaitProcessV1(shell, WaitTimeout_Infinite, &exitCode);
    (void) UD_SYS_CloseV1(shell);
    if (waited != SyscallReturnCode_OKAY) {
      log("agetty: cannot supervise shell");
      return 1;
    }
    (void) write_all(sink, "\n");
  }
}
