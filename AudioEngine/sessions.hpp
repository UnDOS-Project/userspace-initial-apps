#pragma once

// AUDIOEN session manager: clients of \Ports\Audio, their sessions and the
// per-period mix. See Docs/Audio.md.

#include <undoscrt/ipc.h>
#include <undosaudio/protocol.h>

#include "mixer.hpp"

namespace audioen {

constexpr uint32_t kMaxClients = 16;
// One SB16 DMA half: the driver plays 20 ms per IRQ.
constexpr uint32_t kPeriodsPerSecond = 50;
constexpr uint32_t kMaxPeriodFrames = AUDIO_MAX_RATE / kPeriodsPerSecond;

struct Client {
  bool used;
  // Server end returned by AcceptPortConnection. The kernel gives every
  // received message a new handle to the same end, so handle values do not
  // identify a client; replies through this handle do (see Engine).
  HANDLE connection;
};

struct Session {
  bool used;
  bool started;
  uint32_t id;
  uint32_t client;
  HANDLE section;
  HANDLE spaceEvent;
  AudioRingHeader *ring;
  uint8_t *data;
  uint32_t capacity;
  uint32_t frameBytes;
  uint32_t periodBytes;// source bytes for one device period
  AudioFormat format;
  uint16_t volume;
  Resampler resampler;
};

class Engine {
 public:
  bool Initialize(HANDLE port, const AudioFormat &deviceFormat);
  void HandleMessage(const UndosPortMessage &message);
  bool HasStartedSessions() const;
  // Mixes one period into output (2 * PeriodFrames() samples) and returns
  // its byte size.
  uint32_t MixPeriod(int16_t *output);
  // Wakes writers whose ring has room for one more period.
  void SignalSpace();
  uint32_t PeriodFrames() const { return periodFrames_; }

 private:
  void HandleConnect(const UndosPortMessage &message);
  void HandleRequest(const UndosPortMessage &message);
  void HandleConnectionClosed();
  void CreateSession(const UndosPortMessage &message);
  void ControlSession(const UndosPortMessage &message);
  void Reply(HANDLE connection, uint32_t messageId, uint32_t status);
  int FindOwner(uint32_t messageId, UndosPortMessage &reply);
  Session *FindSession(uint32_t id);
  void DestroySession(Session &session, const char *reason);
  uint32_t SessionCount() const;

  HANDLE port_ = 0;
  AudioFormat deviceFormat_{};
  uint32_t periodFrames_ = 0;
  uint32_t generation_ = 1;
  Client clients_[kMaxClients]{};
  Session sessions_[AUDIO_MAX_SESSIONS]{};
  int32_t accumulator_[2 * kMaxPeriodFrames]{};
};

}// namespace audioen
