#pragma once

#include "decoder.hpp"

namespace undos::font::loader {

DecodeError decode_pcf(Bytes file, GrowableArray<uint8_t> &resource);

} // namespace undos::font::loader
