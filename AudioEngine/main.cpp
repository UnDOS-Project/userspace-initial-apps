// AUDIOEN.ELF: the user-mode audio engine. It serves \Ports\Audio, mixes
// all started sessions into one 16-bit stereo stream and writes it to the
// first audio device it can open. See Docs/Audio.md.

#include "sessions.hpp"

#include <stdio.h>
#include <userspace.h>

namespace {

// Fixed list for now; device enumeration from user mode is un-verified.
constexpr const char *kDevices[] = {
    "\\Device\\AudioSB160",
    "\\Device\\AudioSB161",
    "\\Device\\AudioSB162",
    "\\Device\\AudioSB163",
    "\\Device\\AudioES18870",
    "\\Device\\AudioES18871",
    "\\Device\\AudioES18872",
    "\\Device\\AudioES18873",
};
constexpr AudioFormat kDeviceFormat{2, 16, 44100};

audioen::Engine engine;
int16_t period[2 * audioen::kMaxPeriodFrames];

void Log(const char *text) {
  (void) UD_SYS_PrintV1(text);
}

bool OpenDevice(HANDLE &device, const char *&name) {
  for (const char *candidate: kDevices) {
    HANDLE opened = 0;
    if (UD_SYS_OpenV1(candidate, static_cast<FileOpenMode>(FileOpenMode_Read | FileOpenMode_Write),
                      &opened) != SyscallReturnCode_OKAY)
      continue;
    IoctlAudioFormat format{};
    format.sampleRate = kDeviceFormat.sampleRate;
    format.channels = kDeviceFormat.channels;
    format.bits = kDeviceFormat.bits;
    uint32_t outLength = 0;
    const auto status = UD_SYS_ControlV1(opened, IoControlCode_AudioSetFormat,
                                         reinterpret_cast<const uint8_t *>(&format), sizeof format,
                                         nullptr, &outLength);
    if (status == SyscallReturnCode_OKAY) {
      device = opened;
      name = candidate;
      return true;
    }
    char text[96];
    if (snprintf(text, sizeof text, "audioen: %s rejected the mix format (%x)", candidate, status) >= 0)
      Log(text);
    (void) UD_SYS_CloseV1(opened);
  }
  return false;
}

bool WritePeriod(HANDLE device, uint32_t bytes) {
  const auto *data = reinterpret_cast<const uint8_t *>(period);
  uint32_t offset = 0;
  while (offset < bytes) {
    uint32_t transferred = 0;
    const auto status = UD_SYS_WriteV1(device, data + offset, bytes - offset, &transferred);
    if (status != SyscallReturnCode_OKAY || transferred == 0 || transferred > bytes - offset) return false;
    offset += transferred;
  }
  return true;
}

}// namespace

extern "C" int main(int, char **) {
  HANDLE device = 0;
  const char *deviceName = nullptr;
  if (!OpenDevice(device, deviceName)) {
    Log("audioen: no audio device found; exiting");
    return 2;
  }
  HANDLE port = 0;
  const int created = UndosCreatePort(AUDIO_PORT_NAME, &port);
  if (created != SyscallReturnCode_OKAY) {
    char text[80];
    if (snprintf(text, sizeof text, "audioen: cannot create \\Ports\\Audio (%x)", created) >= 0) Log(text);
    return 3;
  }
  if (!engine.Initialize(port, kDeviceFormat)) {
    Log("audioen: unsupported device rate");
    return 4;
  }
  char ready[128];
  if (snprintf(ready, sizeof ready, "audioen: port \\Ports\\Audio ready on %s (%u Hz, %u ch, %u-bit)",
               deviceName, kDeviceFormat.sampleRate, kDeviceFormat.channels, kDeviceFormat.bits) >= 0)
    Log(ready);

  bool writeFailed = false;
  for (;;) {
    // Idle: block until a client sends something. Playing: the device Write
    // below is the clock, so only poll the port.
    uint32_t timeout = engine.HasStartedSessions() ? 0 : WaitTimeout_Infinite;
    for (;;) {
      UndosPortMessage message;
      const int status = UndosReceivePortMessage(port, timeout, &message);
      if (status == SyscallReturnCode_TIMEOUT) break;
      if (status != SyscallReturnCode_OKAY) {
        if (timeout == 0) break;
        char text[64];
        if (snprintf(text, sizeof text, "audioen: port receive failed (%x); exiting", status) >= 0) Log(text);
        return 5;
      }
      engine.HandleMessage(message);
      timeout = 0;
    }
    if (!engine.HasStartedSessions()) continue;

    const uint32_t bytes = engine.MixPeriod(period);
    const bool written = WritePeriod(device, bytes);
    if (!written && !writeFailed) Log("audioen: device write failed; dropping periods");
    writeFailed = !written;
    engine.SignalSpace();
  }
}
