#include "mixer.hpp"

#include <undosaudio/protocol.h>

namespace audioen {

bool IsSupportedFormat(uint16_t channels, uint16_t bits, uint32_t sampleRate) {
  return (channels == 1 || channels == 2) && (bits == 8 || bits == 16) &&
         sampleRate >= AUDIO_MIN_RATE && sampleRate <= AUDIO_MAX_RATE;
}

uint32_t FrameBytes(uint16_t channels, uint16_t bits) {
  return static_cast<uint32_t>(channels) * (bits / 8u);
}

void ResetResampler(Resampler &resampler, uint32_t sourceRate, uint32_t deviceRate) {
  resampler = {};
  // Both rates are at most AUDIO_MAX_RATE, so the shift fits in 32 bits and
  // no 64-bit division (libgcc) is needed.
  resampler.step = deviceRate ? (sourceRate << 16) / deviceRate : kUnityPhase;
  if (resampler.step == 0) resampler.step = 1;
}

namespace {

int32_t ReadSample(const SourceReader &reader, uint32_t offset, uint16_t bits) {
  const uint32_t mask = reader.capacity - 1;
  if (bits == 8) return (static_cast<int32_t>(reader.data[offset & mask]) - 128) * 256;
  const uint32_t low = reader.data[offset & mask];
  const uint32_t high = reader.data[(offset + 1) & mask];
  return static_cast<int16_t>(static_cast<uint16_t>(low | (high << 8)));
}

int32_t Interpolate(int32_t from, int32_t to, uint32_t phase) {
  // A 15-bit fraction keeps (to - from) * fraction inside int32.
  return from + (((to - from) * static_cast<int32_t>(phase >> 1)) >> 15);
}

int32_t ApplyVolume(int32_t sample, uint16_t volume) {
  // 65535 maps to a gain of exactly 65536 (unity) and 0 to silence.
  const int32_t gain = static_cast<int32_t>(volume) + (volume >> 15);
  return (sample * gain) >> 16;
}

}// namespace

bool ReadFrame(SourceReader &reader, int32_t &left, int32_t &right) {
  const uint32_t frameBytes = FrameBytes(reader.channels, reader.bits);
  if (frameBytes == 0 || reader.available < frameBytes) return false;
  const uint32_t sampleBytes = reader.bits / 8u;
  left = ReadSample(reader, reader.index, reader.bits);
  right = reader.channels == 2 ? ReadSample(reader, reader.index + sampleBytes, reader.bits) : left;
  reader.index += frameBytes;
  reader.available -= frameBytes;
  return true;
}

uint32_t MixInto(Resampler &resampler, SourceReader &reader, int32_t *accumulator,
                 uint32_t outFrames, uint16_t volume) {
  if (!resampler.primed) {
    if (!ReadFrame(reader, resampler.curLeft, resampler.curRight)) return 0;
    // Start at the first frame: the advance below moves it into prev.
    resampler.prevLeft = resampler.curLeft;
    resampler.prevRight = resampler.curRight;
    resampler.phase = kUnityPhase;
    resampler.primed = true;
  }
  for (uint32_t frame = 0; frame < outFrames; ++frame) {
    while (resampler.phase >= kUnityPhase) {
      int32_t left = 0;
      int32_t right = 0;
      if (!ReadFrame(reader, left, right)) return frame;
      resampler.prevLeft = resampler.curLeft;
      resampler.prevRight = resampler.curRight;
      resampler.curLeft = left;
      resampler.curRight = right;
      resampler.phase -= kUnityPhase;
    }
    const int32_t left = Interpolate(resampler.prevLeft, resampler.curLeft, resampler.phase);
    const int32_t right = Interpolate(resampler.prevRight, resampler.curRight, resampler.phase);
    accumulator[2 * frame] += ApplyVolume(left, volume);
    accumulator[2 * frame + 1] += ApplyVolume(right, volume);
    resampler.phase += resampler.step;
  }
  return outFrames;
}

void Finish(const int32_t *accumulator, int16_t *output, uint32_t frames) {
  for (uint32_t i = 0; i < 2 * frames; ++i) {
    const int32_t value = accumulator[i];
    output[i] = static_cast<int16_t>(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
  }
}

}// namespace audioen
