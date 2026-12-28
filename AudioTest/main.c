/* audtest.elf: plays a sine tone through AUDIOEN.ELF using UnDOS::Audio.
 *
 * Usage:
 *   audtest.elf [freq_hz] [duration_ms]   Play one 22050 Hz mono 16-bit tone
 *                                         (default: 440 Hz for 1000 ms).
 *   audtest.elf --two                     Play two concurrent client processes
 *                                         (440 Hz and 554 Hz for 1000 ms). */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <undosaudio/audio.h>
#include <undoscrt/ipc.h>
#include <undoscrt/stdio.h>

#define DEFAULT_FREQ_HZ 440u
#define DEFAULT_DURATION_MS 1000u
#define SAMPLE_RATE 22050u
#define CHUNK_FRAMES 512u
#define WRITE_TIMEOUT_MS 2000u

/* 64-entry sine table scaled to 12000 so two mixed clients do not clip. */
static const int16_t kSine64[64] = {
    0,      1176,   2341,   3483,   4592,   5657,   6667,   7613,
    8485,   9276,   9978,   10583,  11087,  11483,  11769,  11942,
    12000,  11942,  11769,  11483,  11087,  10583,  9978,   9276,
    8485,   7613,   6667,   5657,   4592,   3483,   2341,   1176,
    0,      -1176,  -2341,  -3483,  -4592,  -5657,  -6667,  -7613,
    -8485,  -9276,  -9978,  -10583, -11087, -11483, -11769, -11942,
    -12000, -11942, -11769, -11483, -11087, -10583, -9978,  -9276,
    -8485,  -7613,  -6667,  -5657,  -4592,  -3483,  -2341,  -1176,
};

static const char *status_name(int status) {
  switch ((uint32_t)status) {
    case SyscallReturnCode_OKAY: return "OKAY";
    case SyscallReturnCode_INVALID_SIZE: return "INVALID_SIZE";
    case SyscallReturnCode_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
    case SyscallReturnCode_INVALID_ADDRESS: return "INVALID_ADDRESS";
    case SyscallReturnCode_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
    case SyscallReturnCode_UNSUPPORTED: return "UNSUPPORTED";
    case SyscallReturnCode_TIMEOUT: return "TIMEOUT";
    case SyscallReturnCode_RETRY: return "RETRY";
    case SyscallReturnCode_NOT_FOUND: return "NOT_FOUND";
    default: return "UNKNOWN";
  }
}

static int parse_u32(const char *text, uint32_t *out) {
  if (!text || !*text) return 0;
  uint32_t value = 0;
  for (const char *p = text; *p; ++p) {
    if (*p < '0' || *p > '9') return 0;
    const uint32_t digit = (uint32_t)(*p - '0');
    if (value > (0xFFFFFFFFu - digit) / 10u) return 0;
    value = value * 10u + digit;
  }
  *out = value;
  return 1;
}

static int play_tone(uint32_t freqHz, uint32_t durationMs, uint32_t *outUnderruns) {
  uintptr_t connection = 0;
  AudioFormat deviceFormat;
  memset(&deviceFormat, 0, sizeof deviceFormat);

  int status = UndosAudioConnect(&connection, &deviceFormat);
  if (status != SyscallReturnCode_OKAY) {
    printf("audtest: connect failed: %s (0x%x)\n", status_name(status), (unsigned)status);
    return 1;
  }

  const AudioFormat format = {1, 16, SAMPLE_RATE};
  UndosAudioSession session;
  memset(&session, 0, sizeof session);
  status = UndosAudioCreateSession(connection, &format, SAMPLE_RATE / 10u, &session);
  if (status != SyscallReturnCode_OKAY) {
    printf("audtest: create session failed: %s (0x%x)\n", status_name(status), (unsigned)status);
    (void)UndosAudioDisconnect(connection);
    return 1;
  }

  status = UndosAudioStart(&session);
  if (status != SyscallReturnCode_OKAY) {
    printf("audtest: start failed: %s (0x%x)\n", status_name(status), (unsigned)status);
    (void)UndosAudioCloseSession(&session);
    (void)UndosAudioDisconnect(connection);
    return 1;
  }

  /* 12-bit fractional phase over 64-entry LUT: fits in uint32 up to 16 kHz. */
  const uint32_t phaseStep = (freqHz * 64u * 4096u) / SAMPLE_RATE;
  const uint32_t totalFrames = (SAMPLE_RATE / 1000u) * durationMs +
                               ((SAMPLE_RATE % 1000u) * durationMs) / 1000u;
  uint32_t phase = 0;
  uint32_t remaining = totalFrames;
  int16_t pcm[CHUNK_FRAMES];

  while (remaining > 0) {
    const uint32_t chunkFrames = remaining < CHUNK_FRAMES ? remaining : CHUNK_FRAMES;
    for (uint32_t i = 0; i < chunkFrames; ++i) {
      pcm[i] = kSine64[(phase >> 12) & 63u];
      phase += phaseStep;
    }
    const uint32_t bytes = chunkFrames * sizeof(int16_t);
    uint32_t written = 0;
    status = UndosAudioWrite(&session, pcm, bytes, WRITE_TIMEOUT_MS, &written);
    if (status != SyscallReturnCode_OKAY || written != bytes) {
      printf("audtest: write failed: %s (0x%x), written %u/%u\n",
             status_name(status), (unsigned)status, (unsigned)written, (unsigned)bytes);
      (void)UndosAudioCloseSession(&session);
      (void)UndosAudioDisconnect(connection);
      return 1;
    }
    remaining -= chunkFrames;
  }

  /* Wait for the ring to drain before closing so the tail plays out. */
  uint32_t waitedMs = 0;
  while (UndosAudioQueuedBytes(&session) > 0 && waitedMs < WRITE_TIMEOUT_MS) {
    const int waitStatus = UndosWaitForObject(session.spaceEvent, 100u);
    waitedMs += (waitStatus == SyscallReturnCode_OKAY) ? 20u : 100u;
  }

  if (outUnderruns) *outUnderruns = session.ring ? session.ring->underruns : 0u;
  (void)UndosAudioStop(&session);
  (void)UndosAudioCloseSession(&session);
  (void)UndosAudioDisconnect(connection);
  return 0;
}

static int run_two_clients(void) {
  HANDLE input = 0;
  HANDLE output = 0;
  HANDLE error = 0;
  uint32_t handles[3] = {0, 0, 0};
  uint32_t handleCount = 0;
  if (crt_get_std_handle(StdHandleSelector_Stdin, &input) == 0 &&
      crt_get_std_handle(StdHandleSelector_Stdout, &output) == 0 &&
      crt_get_std_handle(StdHandleSelector_Stderr, &error) == 0) {
    handles[0] = (uint32_t)input;
    handles[1] = (uint32_t)output;
    handles[2] = (uint32_t)error;
    handleCount = 3;
  }

  HANDLE child = 0;
  const uint32_t created = UD_SYS_CreateProcessV1(
      "/System/audtest.elf", "554 1000", ProcessFlags_None,
      handleCount ? handles : NULL, handleCount, &child);
  if (created != SyscallReturnCode_OKAY) {
    printf("audtest: cannot start second client: %s (0x%x)\n",
           status_name((int)created), (unsigned)created);
    return 1;
  }

  uint32_t underruns = 0;
  const int parentResult = play_tone(DEFAULT_FREQ_HZ, DEFAULT_DURATION_MS, &underruns);

  uint32_t childExit = 1;
  const uint32_t waited = UD_SYS_WaitProcessV1(child, WaitTimeout_Infinite, &childExit);
  (void)UD_SYS_CloseV1(child);
  if (waited != SyscallReturnCode_OKAY || childExit != 0 || parentResult != 0) {
    printf("audtest: two-client run failed (parent=%d child=%u wait=%s)\n",
           parentResult, (unsigned)childExit, status_name((int)waited));
    return 1;
  }
  printf("audtest: PASS (two clients, underruns %u)\n", (unsigned)underruns);
  return 0;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--two") == 0) {
    return run_two_clients();
  }
  uint32_t freqHz = DEFAULT_FREQ_HZ;
  uint32_t durationMs = DEFAULT_DURATION_MS;
  if (argc >= 2 && (!parse_u32(argv[1], &freqHz) || freqHz < 50u || freqHz > 10000u)) {
    puts("usage: audtest.elf [--two | freq_hz [duration_ms]]");
    return 2;
  }
  if (argc >= 3 && (!parse_u32(argv[2], &durationMs) || durationMs < 50u || durationMs > 10000u)) {
    puts("usage: audtest.elf [--two | freq_hz [duration_ms]]");
    return 2;
  }
  if (argc > 3) {
    puts("usage: audtest.elf [--two | freq_hz [duration_ms]]");
    return 2;
  }

  uint32_t underruns = 0;
  if (play_tone(freqHz, durationMs, &underruns) != 0) return 1;
  printf("audtest: PASS (underruns %u)\n", (unsigned)underruns);
  return 0;
}
