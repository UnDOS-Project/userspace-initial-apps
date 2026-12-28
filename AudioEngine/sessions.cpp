#include "sessions.hpp"

#include <undosaudio/ring.h>

#include <stdio.h>
#include <string.h>

namespace audioen {
namespace {

// No request is open while AUDIOEN probes, so any id returns NOT_FOUND from
// a live connection and a disconnect status from a closed one.
constexpr uint32_t kProbeMessageId = 0xFFFFFFFFu;

void Log(const char *format, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0) {
  char text[160];
  if (snprintf(text, sizeof text, format, a, b, c) < 0) return;
  (void) UD_SYS_PrintV1(text);
}

void PrepareReply(UndosPortMessage &reply, uint32_t status, const void *payload, uint32_t size) {
  memset(&reply, 0, sizeof reply);
  reply.header.type = PortMessageTypeV1_Reply;
  reply.header.status = status;
  reply.header.payloadSize = size;
  if (size) memcpy(reply.payload, payload, size);
}

void CloseHandle(HANDLE handle) {
  if (handle) (void) UD_SYS_CloseV1(handle);
}

}// namespace

bool Engine::Initialize(HANDLE port, const AudioFormat &deviceFormat) {
  port_ = port;
  deviceFormat_ = deviceFormat;
  periodFrames_ = deviceFormat.sampleRate / kPeriodsPerSecond;
  return periodFrames_ > 0 && periodFrames_ <= kMaxPeriodFrames;
}

void Engine::HandleMessage(const UndosPortMessage &message) {
  switch (message.header.type) {
    case PortMessageTypeV1_ConnectionRequest:
      HandleConnect(message);
      break;
    case PortMessageTypeV1_Request:
      HandleRequest(message);
      break;
    case PortMessageTypeV1_ConnectionClosed:
      HandleConnectionClosed();
      break;
    default:
      break;// datagrams carry nothing for AUDIOEN
  }
  // Each received message binds a new handle to the sender's connection
  // end; the stored accept handle keeps the end alive.
  CloseHandle(message.header.connectionHandle);
  for (uint32_t i = 0; i < message.header.handleCount && i < 4; ++i)
    CloseHandle(message.header.handles[i]);
}

void Engine::HandleConnect(const UndosPortMessage &message) {
  const uint32_t requestId = message.header.requestId;
  AudioConnectRequest request{};
  if (message.header.payloadSize != sizeof request) {
    (void) UndosRejectPortConnection(port_, requestId, SyscallReturnCode_INVALID_ARGUMENT, nullptr, 0);
    return;
  }
  memcpy(&request, message.payload, sizeof request);
  if (request.version != AUDIO_PROTOCOL_VERSION) {
    (void) UndosRejectPortConnection(port_, requestId, SyscallReturnCode_INVALID_ARGUMENT, nullptr, 0);
    return;
  }
  Client *slot = nullptr;
  for (auto &client: clients_) {
    if (!client.used) {
      slot = &client;
      break;
    }
  }
  if (!slot) {
    (void) UndosRejectPortConnection(port_, requestId, SyscallReturnCode_OUT_OF_MEMORY, nullptr, 0);
    return;
  }
  const AudioConnectReply accepted{AUDIO_PROTOCOL_VERSION, deviceFormat_, AUDIO_MAX_SESSIONS};
  UndosPortMessage reply;
  PrepareReply(reply, SyscallReturnCode_OKAY, &accepted, sizeof accepted);
  HANDLE connection = 0;
  if (UndosAcceptPortConnection(port_, requestId, &reply, &connection) != SyscallReturnCode_OKAY) return;
  slot->used = true;
  slot->connection = connection;
}

void Engine::HandleRequest(const UndosPortMessage &message) {
  uint32_t op = 0;
  if (message.header.payloadSize >= sizeof op) memcpy(&op, message.payload, sizeof op);
  if (op == AudioOp_CreateSession) {
    CreateSession(message);
  } else if (op >= AudioOp_Start && op <= AudioOp_CloseSession) {
    ControlSession(message);
  } else {
    Reply(message.header.connectionHandle, message.header.messageId, SyscallReturnCode_UNSUPPORTED);
  }
}

void Engine::Reply(HANDLE connection, uint32_t messageId, uint32_t status) {
  UndosPortMessage reply;
  PrepareReply(reply, status, nullptr, 0);
  (void) UndosReplyPort(connection, messageId, &reply);
}

// AUDIOEN handles one request at a time, so only the sender's connection
// end has an open request with this id: the reply succeeds only through the
// sender's stored handle. Returns the client index, or -1.
int Engine::FindOwner(uint32_t messageId, UndosPortMessage &reply) {
  for (uint32_t i = 0; i < kMaxClients; ++i) {
    if (!clients_[i].used) continue;
    if (UndosReplyPort(clients_[i].connection, messageId, &reply) == SyscallReturnCode_OKAY)
      return static_cast<int>(i);
  }
  return -1;
}

void Engine::CreateSession(const UndosPortMessage &message) {
  const HANDLE sender = message.header.connectionHandle;
  const uint32_t messageId = message.header.messageId;
  AudioCreateSessionRequest request{};
  if (message.header.payloadSize != sizeof request) {
    Reply(sender, messageId, SyscallReturnCode_INVALID_SIZE);
    return;
  }
  memcpy(&request, message.payload, sizeof request);
  const AudioFormat &format = request.format;
  if (request.version != AUDIO_PROTOCOL_VERSION ||
      !IsSupportedFormat(format.channels, format.bits, format.sampleRate)) {
    Reply(sender, messageId, SyscallReturnCode_INVALID_ARGUMENT);
    return;
  }
  Session *session = nullptr;
  uint32_t slot = 0;
  for (; slot < AUDIO_MAX_SESSIONS; ++slot) {
    if (!sessions_[slot].used) {
      session = &sessions_[slot];
      break;
    }
  }
  if (!session) {
    Reply(sender, messageId, SyscallReturnCode_OUT_OF_MEMORY);
    return;
  }

  const uint32_t frameBytes = FrameBytes(format.channels, format.bits);
  const uint32_t capacity = AudioRingCapacityFor(frameBytes, request.bufferFrames);
  HANDLE section = 0;
  HANDLE spaceEvent = 0;
  void *base = nullptr;
  uint32_t mapped = 0;
  int status = UndosCreateSection(
      "", AUDIO_RING_DATA_OFFSET + capacity,
      UNDOS_HANDLE_READ | UNDOS_HANDLE_WRITE | UNDOS_HANDLE_DUPLICATE, &section);
  if (status == SyscallReturnCode_OKAY) status = UndosMapSection(section, UNDOS_READ_WRITE, &base, &mapped);
  if (status == SyscallReturnCode_OKAY) status = UndosCreateEvent(0, 0, &spaceEvent);
  if (status != SyscallReturnCode_OKAY) {
    if (base) (void) UndosUnmapSection(base);
    CloseHandle(section);
    Reply(sender, messageId, static_cast<uint32_t>(status));
    return;
  }
  auto *ring = static_cast<AudioRingHeader *>(base);
  memset(base, 0, AUDIO_RING_DATA_OFFSET);
  AudioRingInitialize(ring, frameBytes, capacity);

  const uint32_t id = (generation_++ << 4) | slot;
  const AudioCreateSessionReply created{id, AUDIO_RING_DATA_OFFSET, capacity, frameBytes};
  UndosPortMessage reply;
  PrepareReply(reply, SyscallReturnCode_OKAY, &created, sizeof created);
  reply.header.handleCount = 2;
  reply.header.handles[0] = static_cast<uint32_t>(section);
  reply.header.handleAccess[0] = static_cast<HandleAccess>(UNDOS_HANDLE_READ | UNDOS_HANDLE_WRITE);
  reply.header.handles[1] = static_cast<uint32_t>(spaceEvent);
  reply.header.handleAccess[1] = static_cast<HandleAccess>(UNDOS_HANDLE_READ);
  const int owner = FindOwner(messageId, reply);
  if (owner < 0) {
    (void) UndosUnmapSection(base);
    CloseHandle(section);
    CloseHandle(spaceEvent);
    Reply(sender, messageId, SyscallReturnCode_NOT_FOUND);
    return;
  }

  *session = {};
  session->used = true;
  session->id = id;
  session->client = static_cast<uint32_t>(owner);
  session->section = section;
  session->spaceEvent = spaceEvent;
  session->ring = ring;
  session->data = static_cast<uint8_t *>(base) + AUDIO_RING_DATA_OFFSET;
  session->capacity = capacity;
  session->frameBytes = frameBytes;
  session->periodBytes = frameBytes * (format.sampleRate / kPeriodsPerSecond + 1);
  session->format = format;
  session->volume = kUnityVolume;
  ResetResampler(session->resampler, format.sampleRate, deviceFormat_.sampleRate);
  Log("audioen: session %x created (%u Hz), sessions %u", id, format.sampleRate, SessionCount());
}

void Engine::ControlSession(const UndosPortMessage &message) {
  const HANDLE sender = message.header.connectionHandle;
  const uint32_t messageId = message.header.messageId;
  AudioControlRequest request{};
  if (message.header.payloadSize != sizeof request) {
    Reply(sender, messageId, SyscallReturnCode_INVALID_SIZE);
    return;
  }
  memcpy(&request, message.payload, sizeof request);
  Session *session = FindSession(request.sessionId);
  if (!session) {
    Reply(sender, messageId, SyscallReturnCode_NOT_FOUND);
    return;
  }
  if (request.op == AudioOp_SetVolume && request.value > kUnityVolume) {
    Reply(sender, messageId, SyscallReturnCode_INVALID_ARGUMENT);
    return;
  }
  // The reply goes through the owner's connection; it fails when another
  // client sent the request, and that client sees NOT_FOUND.
  UndosPortMessage reply;
  PrepareReply(reply, SyscallReturnCode_OKAY, nullptr, 0);
  if (UndosReplyPort(clients_[session->client].connection, messageId, &reply) != SyscallReturnCode_OKAY) {
    Reply(sender, messageId, SyscallReturnCode_NOT_FOUND);
    return;
  }
  switch (request.op) {
    case AudioOp_Start:
      session->started = true;
      session->ring->state = AudioRingState_Started;
      break;
    case AudioOp_Stop:
      session->started = false;
      session->ring->state = AudioRingState_Stopped;
      break;
    case AudioOp_SetVolume:
      session->volume = static_cast<uint16_t>(request.value);
      break;
    default:
      DestroySession(*session, "closed");
      break;
  }
}

void Engine::HandleConnectionClosed() {
  UndosPortMessage probe;
  PrepareReply(probe, SyscallReturnCode_OKAY, nullptr, 0);
  for (uint32_t i = 0; i < kMaxClients; ++i) {
    Client &client = clients_[i];
    if (!client.used) continue;
    if (UndosReplyPort(client.connection, kProbeMessageId, &probe) == SyscallReturnCode_NOT_FOUND) continue;
    for (auto &session: sessions_) {
      if (session.used && session.client == i) DestroySession(session, "ended by disconnect");
    }
    CloseHandle(client.connection);
    client = {};
  }
}

Session *Engine::FindSession(uint32_t id) {
  const uint32_t slot = id & 0xF;
  if (slot >= AUDIO_MAX_SESSIONS) return nullptr;
  Session &session = sessions_[slot];
  return session.used && session.id == id ? &session : nullptr;
}

void Engine::DestroySession(Session &session, const char *reason) {
  const uint32_t id = session.id;
  const uint32_t underruns = session.ring->underruns;
  session.ring->state = AudioRingState_Closed;
  AUDIO_RING_BARRIER();
  // Wake a writer that waits for space; it sees the Closed state.
  (void) UndosSetEvent(session.spaceEvent);
  (void) UndosUnmapSection(session.ring);
  CloseHandle(session.section);
  CloseHandle(session.spaceEvent);
  session = {};
  char text[96];
  if (snprintf(text, sizeof text, "audioen: session %x %s, underruns %u, sessions %u", id, reason,
               underruns, SessionCount()) >= 0)
    (void) UD_SYS_PrintV1(text);
}

uint32_t Engine::SessionCount() const {
  uint32_t count = 0;
  for (const auto &session: sessions_) count += session.used ? 1u : 0u;
  return count;
}

bool Engine::HasStartedSessions() const {
  for (const auto &session: sessions_) {
    if (session.used && session.started) return true;
  }
  return false;
}

uint32_t Engine::MixPeriod(int16_t *output) {
  memset(accumulator_, 0, sizeof(int32_t) * 2 * periodFrames_);
  for (auto &session: sessions_) {
    if (!session.used || !session.started) continue;
    AudioRingHeader *ring = session.ring;
    const uint32_t writeIndex = ring->writeIndex;
    const uint32_t readIndex = ring->readIndex;
    if (!AudioRingIsConsistent(session.capacity, writeIndex, readIndex)) {
      // A client broke the ring rules: drop its queued data.
      ring->readIndex = writeIndex;
      ring->underruns = ring->underruns + 1;
      ResetResampler(session.resampler, session.format.sampleRate, deviceFormat_.sampleRate);
      continue;
    }
    uint32_t available = AudioRingUsed(session.capacity, writeIndex, readIndex);
    available -= available % session.frameBytes;
    SourceReader reader{session.data, session.capacity, readIndex, available,
                        session.format.channels, session.format.bits};
    const uint32_t produced = MixInto(session.resampler, reader, accumulator_, periodFrames_, session.volume);
    if (produced < periodFrames_) ring->underruns = ring->underruns + 1;
    AUDIO_RING_BARRIER();
    ring->readIndex = reader.index;
  }
  Finish(accumulator_, output, periodFrames_);
  return periodFrames_ * 4;
}

void Engine::SignalSpace() {
  for (auto &session: sessions_) {
    if (!session.used) continue;
    const uint32_t free = AudioRingFree(session.capacity, session.ring->writeIndex, session.ring->readIndex);
    if (free >= session.periodBytes || free == session.capacity) (void) UndosSetEvent(session.spaceEvent);
  }
}

}// namespace audioen
