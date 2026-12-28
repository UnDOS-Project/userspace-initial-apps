#include "kermit.hpp"

extern "C" {
#include "ek18/cdefs.h"
#define kermit ek_kermit
#include "ek18/kermit.h"
#undef kermit
}

namespace kermit {
namespace {
struct Context {
  k_data core{};
  IO *io{};
  uint8_t output[OBUFLEN]{};
  uint8_t lastAck[200]{};
  size_t lastAckSize{};
  unsigned padding{};
  uint8_t pad{};
  bool open{};
  bool abort{};
  bool ioFailed{};
  bool cleanupFailed{};
  bool errorSent{};
};

Context &context(k_data *core) {
  return *reinterpret_cast<Context *>(core);
}

int transmit(k_data *core, UCHAR *bytes, int size) {
  auto &ctx = context(core);
  uint8_t buffer[200]{};
  size_t length = 0;
  for (unsigned i = 0; i < ctx.padding; ++i) buffer[length++] = ctx.pad;
  if (size < 0 || static_cast<size_t>(size) > sizeof(buffer) - length) return X_ERROR;
  for (int i = 0; i < size; ++i) buffer[length++] = bytes[i];
  if (size >= 4 && bytes[3] == 'Y') {
    ctx.lastAckSize = length;
    for (size_t i = 0; i < length; ++i) ctx.lastAck[i] = buffer[i];
  }
  if (!ctx.io->send(buffer, length)) {
    ctx.ioFailed = true;
    return X_ERROR;
  }
  if (size >= 4 && bytes[3] == 'E') ctx.errorSent = true;
  return X_OK;
}

int open_file(k_data *core, UCHAR *, int mode) {
  return mode == 2 && context(core).open ? X_OK : X_ERROR;
}

int write_file(k_data *core, UCHAR *bytes, int size) {
  auto &ctx = context(core);
  if (size < 0 || !ctx.open || !ctx.io->write(bytes, static_cast<size_t>(size))) {
    ctx.ioFailed = true;
    return X_ERROR;
  }
  return X_OK;
}

int close_file(k_data *core, UCHAR disposition, int) {
  auto &ctx = context(core);
  if (!ctx.open) return X_OK;
  ctx.open = false;
  const bool discard = ctx.abort || ctx.ioFailed || disposition == 'D';
  if (!ctx.io->close(discard)) {
    if (discard) ctx.cleanupFailed = true;
    ctx.ioFailed = true;
    return X_ERROR;
  }
  return ctx.ioFailed ? X_ERROR : X_OK;
}

bool prefix(uint8_t ch) {
  return (ch >= 33 && ch <= 62) || (ch >= 96 && ch <= 126);
}

bool valid_name(const uint8_t *name, size_t size) {
  size_t base = 0, extension = 0;
  bool dot = false;
  for (size_t i = 0; i < size; ++i) {
    const uint8_t ch = name[i];
    if (ch == '.') {
      if (dot || !base) return false;
      dot = true;
    } else {
      if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
            ch == '$' || ch == '~' || ch == '!' || ch == '#' ||
            ch == '%' || ch == '&' || ch == '\'' || ch == '(' ||
            ch == ')' || ch == '@' || ch == '^' || ch == '`' ||
            ch == '{' || ch == '}')) return false;
      if (dot) ++extension;
      else ++base;
    }
  }
  return base && base <= 8 && extension <= 3 && (!dot || extension);
}

// Check quoted fields before E-Kermit decodes them into its fixed buffers.
bool check_data(const k_data &core, const uint8_t *data, size_t size,
                uint8_t *name, size_t &nameSize) {
  nameSize = 0;
  for (size_t i = 0; i < size; ++i) {
    unsigned repeat = 1;
    uint8_t ch = data[i], high = 0;
    if (core.rptflg && ch == static_cast<uint8_t>(core.rptq)) {
      if (++i == size || data[i] < 35 || data[i] > 126) return false;
      repeat = data[i] - 32;
      if (++i == size) return false;
      ch = data[i];
    }
    if (core.parity && ch == static_cast<uint8_t>(core.ebq)) {
      high = 128;
      if (++i == size) return false;
      ch = data[i];
    }
    if (ch == static_cast<uint8_t>(core.r_ctlq)) {
      if (++i == size) return false;
      ch = data[i];
      const uint8_t low = ch & 127;
      if ((low >= 64 && low <= 95) || low == 63) ch ^= 64;
    }
    if (name) {
      if (repeat > 12 - nameSize) return false;
      while (repeat--) name[nameSize++] = ch | high;
    }
  }
  return true;
}

struct Frame {
  uint8_t bytes[96]{};
  size_t size{};
};

int read_frame(IO &io, Frame &frame, unsigned &cancels) {
  bool started = false;
  size_t needed = 0;
  for (unsigned count = 0; count < 256; ++count) {
    uint8_t ch = 0;
    const int result = io.read(ch);
    if (result <= 0) return result;
    if (ch == 3) {
      if (++cancels == 3) return -1;
    } else {
      cancels = 0;
    }
    if (ch == 1) {
      started = true;
      frame.size = 0;
      needed = 0;
      continue;
    }
    if (!started) continue;
    if (!frame.size) {
      if (ch < 35 || ch > 126) return 2;
      needed = static_cast<size_t>(ch - 32) + 2;
    }
    frame.bytes[frame.size++] = ch;
    if (frame.size != needed) continue;
    if (ch != '\r' || frame.bytes[1] < 32 || frame.bytes[1] > 95) return 2;
    unsigned sum = 0;
    for (size_t i = 0; i < frame.size - 2; ++i) {
      if (!frame.bytes[i]) return 2;
      sum += frame.bytes[i];
    }
    const auto checksum = static_cast<uint8_t>(32 + ((sum + ((sum & 192) >> 6)) & 63));
    return checksum == frame.bytes[frame.size - 2] ? 1 : 2;
  }
  return 2;
}
} // namespace

bool Receiver::run() {
  Context ctx{};
  ctx.io = &io_;
  auto &core = ctx.core;
  k_response response{};
  core.binary = BINARY;
  core.xfermode = 1;
  core.remote = 1;
  core.obuf = ctx.output;
  core.obuflen = sizeof(ctx.output);
  core.txd = transmit;
  core.openf = open_file;
  core.writef = write_file;
  core.closef = close_file;
  char empty[] = "";
  if (ek_kermit(K_INIT, &core, 0, 0, empty, &response) != X_OK) {
    error_ = "cannot initialize E-Kermit";
    return false;
  }
  core.s_timo = 5;
  unsigned cancels = 0, retries = 0, timeouts = 0, idle = 0;
  bool done = false;
  const auto fail = [&](const char *message) {
    error_ = message;
    ctx.abort = true;
    char text[] = "receive failed";
    if (!ctx.errorSent) (void) ek_kermit(K_ERROR, &core, 0, 0, text, &response);
    if (ctx.open && close_file(&core, 'D', 2) != X_OK)
      error_ = "cannot remove incomplete file";
    if (ctx.cleanupFailed) error_ = "cannot remove incomplete file";
    return false;
  };
  for (;;) {
    Frame frame{};
    const int result = read_frame(io_, frame, cancels);
    if (done) {
      if (result < 0 || (result == 0 && ++idle >= 10)) return true;
      if (result != 0 && ++retries > 10) return true;
      if (result == 1 && frame.bytes[2] == 'B' &&
          frame.bytes[1] - 32 == ((core.r_seq + 63) & 63)) {
        if (!io_.send(ctx.lastAck, ctx.lastAckSize)) return fail("cannot resend final ACK");
      }
      continue;
    }
    if (result < 0) return fail("input closed or cancelled");
    if (result == 0 && ++timeouts < static_cast<unsigned>(core.r_timo > 0 ? core.r_timo : 5))
      continue;
    timeouts = 0;
    short slot = -1;
    UCHAR *buffer = getrslot(&core, &slot);
    if (!buffer || slot < 0) return fail("E-Kermit packet buffer unavailable");
    if (result != 1) {
      if (++retries > 10) return fail("receive timeout or damaged packets");
      const int status = ek_kermit(K_RUN, &core, slot, 0, empty, &response);
      freerslot(&core, slot);
      if (status != X_OK) return fail("cannot send NAK");
      continue;
    }
    const uint8_t sequence = frame.bytes[1] - 32;
    const uint8_t type = frame.bytes[2];
    const size_t dataSize = frame.size - 5;
    const uint8_t *data = frame.bytes + 3;
    if (sequence == ((core.r_seq + 63) & 63) && core.state != R_WAIT) {
      freerslot(&core, slot);
      if (++retries > 10 || !ctx.lastAckSize || !io_.send(ctx.lastAck, ctx.lastAckSize))
        return fail("cannot resend ACK");
      continue;
    }
    if (sequence == core.r_seq) {
      if (core.state == R_WAIT && type == 'S') {
        if ((dataSize && (data[0] < 46 || data[0] > 126)) ||
            (dataSize > 1 && (data[1] < 32 || data[1] > 126)) ||
            (dataSize > 2 && (data[2] < 32 || data[2] > 126)) ||
            (dataSize > 4 && (data[4] < 32 || data[4] > 63)) ||
            (dataSize > 5 && !prefix(data[5])) ||
            (dataSize > 6 && prefix(data[6]) && dataSize > 5 && data[6] == data[5]) ||
            (dataSize > 6 && data[6] == 'Y' && dataSize > 5 && data[5] == '&') ||
            (dataSize > 8 && prefix(data[8]) &&
             ((dataSize > 5 && data[8] == data[5]) ||
              (dataSize > 6 && prefix(data[6]) && data[8] == data[6]) ||
              (dataSize > 6 && data[6] == 'Y' && data[8] == '&')))) {
          freerslot(&core, slot);
          return fail("invalid send parameters");
        }
        if (dataSize > 2) ctx.padding = data[2] - 32;
        if (dataSize > 3) ctx.pad = data[3] ^ 64;
        if (dataSize > 6 && data[6] == '#') core.s_ctlq = '!';
        if (dataSize <= 6) core.ebq = 'N';
        if (dataSize > 6 && data[6] == 'Y') core.parity = 1;
      } else if (type == 'F' || type == 'D') {
        uint8_t name[13]{};
        size_t length = 0;
        const bool filename = type == 'F' && core.state == R_FILE;
        if (!check_data(core, data, dataSize, filename ? name : nullptr, length) ||
            (filename && !valid_name(name, length))) {
          freerslot(&core, slot);
          return fail(filename ? "filename must be a plain 8.3 name" : "invalid quoted data");
        }
        if (filename) {
          name[length] = 0;
          if (!io_.open(reinterpret_cast<const char *>(name))) {
            freerslot(&core, slot);
            return fail("cannot create file or file exists");
          }
          ctx.open = true;
        }
      } else if (type == 'Z' && (dataSize > 1 || (dataSize && data[0] != 'D'))) {
        freerslot(&core, slot);
        return fail("invalid EOF packet");
      }
    }
    for (size_t i = 0; i < frame.size - 1; ++i) buffer[i] = frame.bytes[i];
    const int status = ek_kermit(K_RUN, &core, slot, static_cast<int>(frame.size - 1),
                                 empty, &response);
    freerslot(&core, slot);
    if (ctx.ioFailed || status == X_ERROR) return fail("E-Kermit receive or file I/O failed");
    if (status == X_DONE) done = true;
    retries = 0;
  }
}
} // namespace kermit
