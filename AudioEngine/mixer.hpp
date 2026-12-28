#pragma once

// AUDIOEN mixer: format conversion, linear resampling, volume and
// saturation. HAL-free and syscall-free so the hosted tests can build it.
// The output is always 16-bit stereo at the device rate.

#include <stdint.h>

namespace audioen {

// Reads interleaved PCM frames from a session ring. The reader advances
// index; the engine publishes it as the ring readIndex after the mix.
struct SourceReader {
  const uint8_t *data;
  uint32_t capacity; // power of two
  uint32_t index;    // free-running byte index
  uint32_t available;// bytes left to read
  uint16_t channels; // 1 or 2
  uint16_t bits;     // 8 or 16
};

// 16.16 fixed-point linear resampler state for one session. prev is the
// source frame at the integer position and cur the next one; phase is the
// fraction between them.
struct Resampler {
  uint32_t step;
  uint32_t phase;
  int32_t prevLeft;
  int32_t prevRight;
  int32_t curLeft;
  int32_t curRight;
  bool primed;
};

constexpr uint32_t kUnityPhase = 1u << 16;
constexpr uint16_t kUnityVolume = 65535;

bool IsSupportedFormat(uint16_t channels, uint16_t bits, uint32_t sampleRate);
uint32_t FrameBytes(uint16_t channels, uint16_t bits);

void ResetResampler(Resampler &resampler, uint32_t sourceRate, uint32_t deviceRate);

// Reads one frame as 16-bit stereo. Returns false when no whole frame is left.
bool ReadFrame(SourceReader &reader, int32_t &left, int32_t &right);

// Adds up to outFrames stereo frames to accumulator (2 * outFrames values)
// with the volume applied. Returns the frames produced; fewer than outFrames
// means the source ran out of data (an underrun).
uint32_t MixInto(Resampler &resampler, SourceReader &reader, int32_t *accumulator,
                 uint32_t outFrames, uint16_t volume);

// Saturates the accumulator to 16-bit samples (2 * frames values).
void Finish(const int32_t *accumulator, int16_t *output, uint32_t frames);

}// namespace audioen
