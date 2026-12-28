#pragma once

#include <stddef.h>
#include <stdint.h>

namespace kermit {
struct IO {
protected:
  ~IO() = default;

public:
  // 1: byte, 0: one-second timeout, -1: closed or failed input.
  virtual int read(uint8_t &byte) = 0;
  virtual bool send(const uint8_t *bytes, size_t count) = 0;
  virtual bool open(const char *name) = 0;
  virtual bool write(const uint8_t *bytes, size_t count) = 0;
  virtual bool close(bool discard) = 0;
};

class Receiver {
public:
  explicit Receiver(IO &io) : io_(io) {}
  bool run();
  const char *error() const { return error_; }

private:
  IO &io_;
  const char *error_ = nullptr;
};
} // namespace kermit
