#include "pcf_decoder.hpp"

namespace undos::font::loader {
namespace {

constexpr uint32_t PcfMagic = 0x70636601;
constexpr uint32_t PcfBitmap = 8;
constexpr uint32_t PcfMetrics = 4;
constexpr uint32_t PcfProperties = 1;
constexpr uint32_t PcfEncoding = 32;
constexpr uint32_t PcfBdfAccelerators = 0x100;
constexpr uint32_t PcfCompressedMetrics = 0x100;
constexpr uint32_t PcfAcceleratorInkBounds = 0x100;
constexpr uint32_t PcfGlyphPadMask = 3;
constexpr uint32_t PcfByteOrderMask = 4;
constexpr uint32_t PcfBitOrderMask = 8;
constexpr uint32_t PcfScanUnitMask = 0x30;
constexpr uint32_t PcfFormatFlags = 0x3f;
constexpr uint32_t MaxMappings = 65536;

using Buffer = GrowableArray<uint8_t>;

uint32_t le16(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }
uint32_t le32(const uint8_t *p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}
uint32_t read16(const uint8_t *p, bool bigEndian) {
  return bigEndian ? (uint32_t(p[0]) << 8) | p[1] : le16(p);
}
uint32_t read32(const uint8_t *p, bool bigEndian) {
  if (!bigEndian) return le32(p);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | p[3];
}
int32_t signed16(const uint8_t *p, bool bigEndian) {
  const uint32_t value = read16(p, bigEndian);
  return value < 32768 ? static_cast<int32_t>(value)
                       : static_cast<int32_t>(value) - 65536;
}
bool has(Bytes bytes, size_t offset, size_t size) {
  return offset <= bytes.size && size <= bytes.size - offset;
}
bool table_ends_at(Bytes bytes, size_t end) {
  if (end == bytes.size) return true;
  if (end > bytes.size || bytes.size != aligned(static_cast<uint32_t>(end)) ||
      bytes.size - end > 3) return false;
  for (size_t i = end; i < bytes.size; ++i)
    if (bytes.data[i]) return false;
  return true;
}
bool valid_format(uint32_t format, uint32_t allowedHigh = 0) {
  return !(format & ~(PcfFormatFlags | allowedHigh));
}
uint32_t glyph_pad(uint32_t format) { return 1u << (format & PcfGlyphPadMask); }
uint32_t scan_unit(uint32_t format) { return 1u << ((format & PcfScanUnitMask) >> 4); }
bool big_endian(uint32_t format) { return (format & PcfByteOrderMask) != 0; }
bool msb_first(uint32_t format) { return (format & PcfBitOrderMask) != 0; }

struct Table {
  uint32_t type{0};
  Bytes bytes{};
};
struct Metric {
  int32_t left{0}, right{0}, advance{0}, ascent{0}, descent{0};
};
struct Glyph {
  int32_t advance{0}, left{0}, top{0};
  uint32_t width{0}, height{0}, stride{0}, bitmapOffset{0}, bitmapSize{0};
};
struct Mapping {
  uint32_t codepoint{0}, glyph{0};
};

class PcfDecoder {
public:
  explicit PcfDecoder(Bytes bytes) : file_(bytes) {}
  DecodeError run(Buffer &resource);

private:
  Bytes file_{};
  Table tables_[32]{};
  uint32_t tableCount_{0};
  Bytes propertyStrings_{};
  uint32_t ppem_{0}, ascent_{0}, descent_{0};
  uint32_t defaultGlyph_{UINT32_MAX};
  bool hasAscent_{false}, hasDescent_{false};
  GrowableArray<Metric> metrics_;
  GrowableArray<Glyph> glyphs_;
  GrowableArray<Mapping> mappings_;
  Buffer masks_;

  DecodeError directory();
  DecodeError read_properties(Bytes bytes);
  DecodeError read_metrics(Bytes bytes);
  DecodeError read_bitmaps(Bytes bytes);
  DecodeError read_encoding(Bytes bytes);
  bool property(Bytes bytes, uint32_t count, const char *name,
                uint32_t &value, bool &isString) const;
  bool property_string(Bytes bytes, uint32_t count, const char *name,
                       const char *expected) const;
  bool string_equals(uint32_t offset, const char *expected) const;
  DecodeError write_resource(Buffer &out);
};

DecodeError PcfDecoder::directory() {
  if (!file_.data || file_.size < 8 || file_.size > MaxFileBytes)
    return DecodeError::InvalidSize;
  if (le32(file_.data) != PcfMagic) return DecodeError::UnsupportedFormat;
  tableCount_ = le32(file_.data + 4);
  if (!tableCount_ || tableCount_ > 32 || !has(file_, 8, size_t{tableCount_} * 16))
    return DecodeError::InvalidDirectory;
  const size_t directoryEnd = 8 + size_t{tableCount_} * 16;
  for (uint32_t i = 0; i < tableCount_; ++i) {
    const auto *entry = file_.data + 8 + size_t{i} * 16;
    const uint32_t type = le32(entry), format = le32(entry + 4);
    const uint32_t size = le32(entry + 8), offset = le32(entry + 12);
    if (offset < directoryEnd || offset > file_.size) return DecodeError::InvalidDirectory;
    size_t available = size;
    if (!has(file_, offset, size)) {
      const uint32_t serializedAccelBytes = (format & PcfAcceleratorInkBounds) ? 96 : 48;
      // bdftopcf declares these terminal tables as 100 bytes but writes 48 or 96.
      if (type != PcfBdfAccelerators || size != 100 ||
          file_.size - offset != serializedAccelBytes)
        return DecodeError::InvalidDirectory;
      available = serializedAccelBytes;
    }
    for (uint32_t j = 0; j < i; ++j) {
      const auto *previous = file_.data + 8 + size_t{j} * 16;
      const uint32_t priorType = le32(previous);
      uint32_t priorSize = le32(previous + 8);
      const uint32_t priorOffset = le32(previous + 12);
      if (!has(file_, priorOffset, priorSize) && priorType == PcfBdfAccelerators &&
          priorSize == 100)
        priorSize = static_cast<uint32_t>(file_.size - priorOffset);
      if (priorType == type ||
          (available && priorSize && offset < priorOffset + priorSize &&
           priorOffset < offset + available))
        return DecodeError::InvalidDirectory;
    }
    tables_[i] = {.type = type, .bytes = {.data = file_.data + offset, .size = available}};
  }
  return DecodeError::None;
}

bool PcfDecoder::string_equals(uint32_t offset, const char *expected) const {
  if (offset >= propertyStrings_.size) return false;
  size_t length = 0;
  while (expected[length]) ++length;
  if (length >= propertyStrings_.size - offset || propertyStrings_.data[offset + length])
    return false;
  for (size_t i = 0; i < length; ++i)
    if (propertyStrings_.data[offset + i] != static_cast<uint8_t>(expected[i])) return false;
  return true;
}

bool PcfDecoder::property(Bytes bytes, uint32_t count, const char *name,
                          uint32_t &value, bool &isString) const {
  bool found = false;
  const bool big = big_endian(le32(bytes.data));
  for (uint32_t i = 0; i < count; ++i) {
    const auto *entry = bytes.data + 8 + size_t{i} * 9;
    if (!string_equals(read32(entry, big), name)) continue;
    if (found) return false;
    found = true;
    isString = entry[4] != 0;
    value = read32(entry + 5, big);
  }
  return found;
}

bool PcfDecoder::property_string(Bytes bytes, uint32_t count, const char *name,
                                 const char *expected) const {
  uint32_t value = 0;
  bool isString = false;
  if (!property(bytes, count, name, value, isString) || !isString) return false;
  return string_equals(value, expected);
}

DecodeError PcfDecoder::read_properties(Bytes bytes) {
  if (bytes.size < 12) return DecodeError::InvalidDirectory;
  const uint32_t format = le32(bytes.data);
  if (!valid_format(format)) return DecodeError::UnsupportedFormat;
  const bool big = big_endian(format);
  const uint32_t count = read32(bytes.data + 4, big);
  if (count > 1024 || !has(bytes, 8, size_t{count} * 9))
    return DecodeError::InvalidDirectory;
  size_t stringsSizeAt = 8 + size_t{count} * 9;
  const size_t alignedStringsSizeAt = aligned(static_cast<uint32_t>(stringsSizeAt));
  if (!has(bytes, stringsSizeAt, alignedStringsSizeAt - stringsSizeAt + 4))
    return DecodeError::InvalidDirectory;
  for (size_t i = stringsSizeAt; i < alignedStringsSizeAt; ++i)
    if (bytes.data[i]) return DecodeError::InvalidDirectory;
  const uint32_t stringsSize = read32(bytes.data + alignedStringsSizeAt, big);
  const size_t stringsAt = alignedStringsSizeAt + 4;
  if (!has(bytes, stringsAt, stringsSize) ||
      aligned(static_cast<uint32_t>(stringsAt + stringsSize)) != bytes.size)
    return DecodeError::InvalidDirectory;
  for (size_t i = stringsAt + stringsSize; i < bytes.size; ++i)
    if (bytes.data[i]) return DecodeError::InvalidDirectory;
  propertyStrings_ = {.data = bytes.data + stringsAt, .size = stringsSize};
  uint32_t propertyNameOffsets[1024]{};
  for (uint32_t i = 0; i < count; ++i) {
    const auto *entry = bytes.data + 8 + size_t{i} * 9;
    const uint32_t name = read32(entry, big);
    if (entry[4] > 1 || name >= propertyStrings_.size || !propertyStrings_.data[name])
      return DecodeError::InvalidDirectory;
    for (uint32_t j = 0; j < i; ++j) {
      uint32_t previous = propertyNameOffsets[j];
      size_t a = name, b = previous;
      while (a < propertyStrings_.size && b < propertyStrings_.size &&
             propertyStrings_.data[a] == propertyStrings_.data[b] &&
             propertyStrings_.data[a]) {
        ++a;
        ++b;
      }
      if (a < propertyStrings_.size && b < propertyStrings_.size &&
          propertyStrings_.data[a] == propertyStrings_.data[b])
        return DecodeError::InvalidDirectory;
    }
    propertyNameOffsets[i] = name;
    size_t nameEnd = name;
    while (nameEnd < propertyStrings_.size && propertyStrings_.data[nameEnd]) ++nameEnd;
    if (nameEnd == propertyStrings_.size) return DecodeError::InvalidDirectory;
    if (entry[4]) {
      const uint32_t value = read32(entry + 5, big);
      if (value >= propertyStrings_.size) return DecodeError::InvalidDirectory;
      size_t at = value;
      while (at < propertyStrings_.size && propertyStrings_.data[at]) ++at;
      if (at == propertyStrings_.size) return DecodeError::InvalidDirectory;
    }
  }
  uint32_t pixelSize = 0;
  bool pixelSizeString = false;
  if (!property(bytes, count, "PIXEL_SIZE", pixelSize, pixelSizeString) ||
      pixelSizeString || !pixelSize || pixelSize > MaxBitmapPpem)
    return DecodeError::InvalidMetrics;
  ppem_ = pixelSize;

  const bool hasAscent = property(bytes, count, "FONT_ASCENT", ascent_, pixelSizeString);
  if (hasAscent && pixelSizeString) return DecodeError::InvalidMetrics;
  bool descentString = false;
  const bool hasDescent = property(bytes, count, "FONT_DESCENT", descent_, descentString);
  if (hasDescent && descentString) return DecodeError::InvalidMetrics;
  if (hasAscent != hasDescent) return DecodeError::InvalidMetrics;
  hasAscent_ = hasAscent;
  hasDescent_ = hasDescent;
  if (!property_string(bytes, count, "CHARSET_REGISTRY", "ISO10646") &&
      !property_string(bytes, count, "CHARSET_REGISTRY", "ISO8859"))
    return DecodeError::UnsupportedFormat;
  return DecodeError::None;
}

DecodeError PcfDecoder::read_metrics(Bytes bytes) {
  if (bytes.size < 6) return DecodeError::InvalidDirectory;
  const uint32_t format = le32(bytes.data);
  const bool compressed = (format & PcfCompressedMetrics) != 0;
  if (!valid_format(format, compressed ? PcfCompressedMetrics : 0))
    return DecodeError::UnsupportedFormat;
  const bool big = big_endian(format);
  uint32_t count = 0;
  size_t at = 4;
  if (compressed) {
    count = read16(bytes.data + at, big);
    at += 2;
  } else {
    if (!has(bytes, at, 4)) return DecodeError::InvalidDirectory;
    count = read32(bytes.data + at, big);
    at += 4;
  }
  if (!count || count > MaxGlyphs) return DecodeError::ResourceLimit;
  const size_t recordSize = compressed ? 5 : 12;
  if (!has(bytes, at, size_t{count} * recordSize) ||
      !table_ends_at(bytes, at + size_t{count} * recordSize))
    return DecodeError::InvalidDirectory;
  metrics_.resize(count);
  for (uint32_t i = 0; i < count; ++i) {
    const auto *entry = bytes.data + at + size_t{i} * recordSize;
    Metric metric{};
    if (compressed) {
      metric.left = static_cast<int32_t>(entry[0]) - 128;
      metric.right = static_cast<int32_t>(entry[1]) - 128;
      metric.advance = static_cast<int32_t>(entry[2]) - 128;
      metric.ascent = static_cast<int32_t>(entry[3]) - 128;
      metric.descent = static_cast<int32_t>(entry[4]) - 128;
    } else {
      metric.left = signed16(entry, big);
      metric.right = signed16(entry + 2, big);
      metric.advance = signed16(entry + 4, big);
      metric.ascent = signed16(entry + 6, big);
      metric.descent = signed16(entry + 8, big);
    }
    const int64_t width = static_cast<int64_t>(metric.right) - metric.left;
    const int64_t height = static_cast<int64_t>(metric.ascent) + metric.descent;
    if (width < 0 || width > MaxBitmapSide || height < 0 || height > MaxBitmapSide ||
        metric.advance < 0 || metric.advance > static_cast<int32_t>(MaxBitmapSide) ||
        metric.left < -static_cast<int32_t>(MaxBitmapSide) ||
        metric.left > static_cast<int32_t>(MaxBitmapSide) ||
        metric.ascent < -static_cast<int32_t>(MaxBitmapSide) ||
        metric.ascent > static_cast<int32_t>(MaxBitmapSide) ||
        metric.descent < -static_cast<int32_t>(MaxBitmapSide) ||
        metric.descent > static_cast<int32_t>(MaxBitmapSide))
      return DecodeError::InvalidMetrics;
    metrics_[i] = metric;
  }
  return DecodeError::None;
}

DecodeError PcfDecoder::read_bitmaps(Bytes bytes) {
  if (bytes.size < 8 + 16) return DecodeError::InvalidDirectory;
  const uint32_t format = le32(bytes.data);
  if (!valid_format(format)) return DecodeError::UnsupportedFormat;
  const bool big = big_endian(format), msb = msb_first(format);
  const uint32_t pad = glyph_pad(format), unit = scan_unit(format);
  const uint32_t count = read32(bytes.data + 4, big);
  if (count != metrics_.size()) return DecodeError::InvalidMetrics;
  const size_t offsetsAt = 8;
  const size_t sizesAt = offsetsAt + size_t{count} * 4;
  const size_t dataAt = sizesAt + 16;
  if (!has(bytes, offsetsAt, size_t{count} * 4 + 16)) return DecodeError::InvalidDirectory;
  const uint32_t bitmapBytes = read32(bytes.data + sizesAt + (format & PcfGlyphPadMask) * 4, big);
  if (!has(bytes, dataAt, bitmapBytes) ||
      !table_ends_at(bytes, dataAt + bitmapBytes))
    return DecodeError::InvalidDirectory;
  for (size_t i = dataAt + bitmapBytes; i < bytes.size; ++i)
    if (bytes.data[i]) return DecodeError::InvalidDirectory;

  Buffer normalized;
  normalized.resize(bitmapBytes);
  for (uint32_t i = 0; i < bitmapBytes; ++i) {
    uint8_t value = bytes.data[dataAt + i];
    if (!msb) {
      uint8_t reversed = 0;
      for (uint32_t bit = 0; bit < 8; ++bit)
        if (value & (1u << bit)) reversed |= static_cast<uint8_t>(0x80u >> bit);
      value = reversed;
    }
    normalized[i] = value;
  }
  if (big != msb) {
    if (bitmapBytes % unit) return DecodeError::UnsupportedFormat;
    for (uint32_t at = 0; at < bitmapBytes; at += unit)
      for (uint32_t i = 0; i < unit / 2; ++i) {
        const uint8_t value = normalized[at + i];
        normalized[at + i] = normalized[at + unit - 1 - i];
        normalized[at + unit - 1 - i] = value;
      }
  }

  glyphs_.resize(count);
  uint32_t expectedOffset = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t offset = read32(bytes.data + offsetsAt + size_t{i} * 4, big);
    const auto &metric = metrics_[i];
    const uint32_t width = static_cast<uint32_t>(metric.right - metric.left);
    const uint32_t height = static_cast<uint32_t>(metric.ascent + metric.descent);
    const uint32_t rowBytes = ((width + pad * 8 - 1) / (pad * 8)) * pad;
    const uint64_t size = uint64_t{rowBytes} * height;
    if (size > UINT32_MAX || offset != expectedOffset ||
        size > bitmapBytes - expectedOffset)
      return DecodeError::InvalidDirectory;
    const uint32_t outputWidth = width && height ? width : 0;
    const uint32_t outputHeight = width && height ? height : 0;
    const uint32_t stride = outputWidth ? (outputWidth + 7) / 8 : 0;
    const uint32_t maskSize = stride * outputHeight;
    if (maskSize > MaxBitmapMaskBytes) return DecodeError::ResourceLimit;
    const size_t maskStart = masks_.size();
    if (maskSize > MaxResourceBytes - masks_.size()) return DecodeError::ResourceLimit;
    masks_.resize(maskStart + maskSize);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t source = normalized[offset + y * rowBytes + x / 8];
        const bool set = source & (0x80u >> (x & 7));
        if (set) masks_[maskStart + size_t{y} * stride + x / 8] |=
                     static_cast<uint8_t>(0x80u >> (x & 7));
      }
    }
    glyphs_[i] = {.advance = metric.advance, .left = metric.left, .top = metric.ascent,
                  .width = outputWidth, .height = outputHeight, .stride = stride,
                  .bitmapOffset = static_cast<uint32_t>(maskStart), .bitmapSize = maskSize};
    expectedOffset += static_cast<uint32_t>(size);
  }
  if (expectedOffset != bitmapBytes) return DecodeError::InvalidGlyph;
  return DecodeError::None;
}

DecodeError PcfDecoder::read_encoding(Bytes bytes) {
  if (bytes.size < 14) return DecodeError::InvalidDirectory;
  const uint32_t format = le32(bytes.data);
  if (!valid_format(format)) return DecodeError::UnsupportedFormat;
  const bool big = big_endian(format);
  const uint32_t minByte2 = read16(bytes.data + 4, big);
  const uint32_t maxByte2 = read16(bytes.data + 6, big);
  const uint32_t minByte1 = read16(bytes.data + 8, big);
  const uint32_t maxByte1 = read16(bytes.data + 10, big);
  const uint32_t defaultCharacter = read16(bytes.data + 12, big);
  if (minByte2 > maxByte2 || minByte1 > maxByte1 || maxByte2 > 0xff || maxByte1 > 0xff)
    return DecodeError::InvalidCmap;
  const uint32_t rows = maxByte1 - minByte1 + 1;
  const uint32_t columns = maxByte2 - minByte2 + 1;
  const uint64_t cells = uint64_t{rows} * columns;
  if (cells > MaxMappings || !has(bytes, 14, static_cast<size_t>(cells) * 2) ||
      !table_ends_at(bytes, 14 + static_cast<size_t>(cells) * 2))
    return DecodeError::InvalidDirectory;
  const auto properties = [&]() -> Bytes {
    for (uint32_t i = 0; i < tableCount_; ++i)
      if (tables_[i].type == PcfProperties) return tables_[i].bytes;
    return {};
  }();
  if (!properties.data) return DecodeError::MissingTable;
  const uint32_t propFormat = le32(properties.data);
  const bool propBig = (propFormat & PcfByteOrderMask) != 0;
  const uint32_t propCount = read32(properties.data + 4, propBig);
  const bool unicode = property_string(properties, propCount, "CHARSET_REGISTRY", "ISO10646") &&
                       property_string(properties, propCount, "CHARSET_ENCODING", "1");
  const bool latin1 = property_string(properties, propCount, "CHARSET_REGISTRY", "ISO8859") &&
                      property_string(properties, propCount, "CHARSET_ENCODING", "1");
  if (!unicode && !latin1) return DecodeError::UnsupportedFormat;
  if (latin1 && (minByte1 != 0 || maxByte1 != 0 || maxByte2 > 0xff))
    return DecodeError::UnsupportedFormat;

  for (uint32_t row = 0; row < rows; ++row) {
    for (uint32_t column = 0; column < columns; ++column) {
      const uint32_t glyph = read16(bytes.data + 14 + (size_t{row} * columns + column) * 2, big);
      if (glyph == 0xffff) continue;
      if (glyph >= glyphs_.size()) return DecodeError::InvalidCmap;
      const uint32_t byte1 = minByte1 + row, byte2 = minByte2 + column;
      const uint32_t codepoint = unicode ? (byte1 << 8) | byte2 : byte2;
      if (codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        return DecodeError::InvalidCmap;
      if (mappings_.size() == MaxMappings) return DecodeError::ResourceLimit;
      mappings_.push_back({.codepoint = codepoint, .glyph = glyph});
    }
  }
  if (defaultCharacter != 0xffff) {
    const uint32_t byte1 = defaultCharacter >> 8, byte2 = defaultCharacter & 0xff;
    if (byte1 >= minByte1 && byte1 <= maxByte1 &&
        byte2 >= minByte2 && byte2 <= maxByte2) {
      const uint32_t row = byte1 - minByte1, column = byte2 - minByte2;
      const uint32_t glyph = read16(bytes.data + 14 + (size_t{row} * columns + column) * 2, big);
      if (glyph != 0xffff) defaultGlyph_ = glyph;
    }
  }
  return mappings_.empty() ? DecodeError::InvalidCmap : DecodeError::None;
}

DecodeError PcfDecoder::write_resource(Buffer &out) {
  if (glyphs_.empty() || mappings_.empty() || ppem_ < 1 || ppem_ > MaxBitmapPpem)
    return DecodeError::InvalidMetrics;
  if (!hasAscent_ && !hasDescent_) {
    ascent_ = descent_ = 0;
    for (const auto &metric : metrics_) {
      if (metric.ascent > 0 && static_cast<uint32_t>(metric.ascent) > ascent_)
        ascent_ = static_cast<uint32_t>(metric.ascent);
      if (metric.descent > 0 && static_cast<uint32_t>(metric.descent) > descent_)
        descent_ = static_cast<uint32_t>(metric.descent);
    }
  }
  if (!ascent_ || !descent_ || ascent_ > MaxBitmapSide || descent_ > MaxBitmapSide)
    return DecodeError::InvalidMetrics;

  Buffer ranges;
  for (size_t i = 0; i < mappings_.size();) {
    const uint32_t first = mappings_[i].codepoint, firstGlyph = mappings_[i].glyph;
    uint32_t last = first;
    ++i;
    while (i < mappings_.size() && mappings_[i].codepoint == last + 1 &&
           mappings_[i].glyph == firstGlyph + (last + 1 - first)) {
      last = mappings_[i].codepoint;
      ++i;
    }
    const size_t at = ranges.size();
    ranges.resize(at + CmapSize);
    write_u32(ranges.data() + at, first);
    write_u32(ranges.data() + at + 4, last);
    write_u32(ranges.data() + at + 8, firstGlyph);
  }

  const uint64_t glyphOffset = BitmapHeaderSize;
  const uint64_t mappingOffset = glyphOffset + uint64_t{glyphs_.size()} * BitmapGlyphSize;
  const uint64_t maskOffset = mappingOffset + ranges.size();
  const uint64_t rawSize = maskOffset + masks_.size();
  if (ranges.size() % CmapSize || rawSize > MaxResourceBytes - 3)
    return DecodeError::ResourceLimit;
  const uint32_t total = aligned(static_cast<uint32_t>(rawSize));
  if (total > MaxResourceBytes) return DecodeError::ResourceLimit;
  out.resize(total);
  const uint32_t header[] = {
      BitmapMagic, BitmapVersion, BitmapHeaderSize, total,
      static_cast<uint32_t>(glyphs_.size()), static_cast<uint32_t>(ranges.size() / CmapSize),
      ppem_, ascent_, descent_, 0, static_cast<uint32_t>(glyphOffset),
      static_cast<uint32_t>(mappingOffset), static_cast<uint32_t>(maskOffset),
      static_cast<uint32_t>(masks_.size()), defaultGlyph_, 0,
  };
  for (uint32_t i = 0; i < 16; ++i) write_u32(out.data() + i * 4, header[i]);
  size_t maskAt = static_cast<size_t>(maskOffset);
  for (size_t i = 0; i < glyphs_.size(); ++i) {
    const auto &source = glyphs_[i];
    auto *record = out.data() + glyphOffset + i * BitmapGlyphSize;
    write_u32(record, static_cast<uint32_t>(source.advance));
    write_u32(record + 4, static_cast<uint32_t>(source.left));
    write_u32(record + 8, static_cast<uint32_t>(source.top));
    write_u32(record + 12, source.width);
    write_u32(record + 16, source.height);
    write_u32(record + 20, source.stride);
    write_u32(record + 24, static_cast<uint32_t>(maskAt));
    write_u32(record + 28, source.bitmapSize);
    for (uint32_t j = 0; j < source.bitmapSize; ++j) out[maskAt + j] = masks_[source.bitmapOffset + j];
    maskAt += source.bitmapSize;
  }
  for (size_t i = 0; i < ranges.size(); ++i) out[mappingOffset + i] = ranges[i];
  return validate_bitmap({.data = out.data(), .size = out.size()}) == Error::None
             ? DecodeError::None : DecodeError::InvalidGlyph;
}

DecodeError PcfDecoder::run(Buffer &resource) {
  if (const auto error = directory(); error != DecodeError::None) return error;
  Table *bitmap = nullptr, *metrics = nullptr, *properties = nullptr, *encoding = nullptr;
  for (uint32_t i = 0; i < tableCount_; ++i) {
    switch (tables_[i].type) {
      case PcfBitmap: bitmap = &tables_[i]; break;
      case PcfMetrics: metrics = &tables_[i]; break;
      case PcfProperties: properties = &tables_[i]; break;
      case PcfEncoding: encoding = &tables_[i]; break;
      default: break;
    }
  }
  if (!bitmap || !metrics || !properties || !encoding) return DecodeError::MissingTable;
  if (const auto error = read_properties(properties->bytes); error != DecodeError::None) return error;
  if (const auto error = read_metrics(metrics->bytes); error != DecodeError::None) return error;
  if (const auto error = read_bitmaps(bitmap->bytes); error != DecodeError::None) return error;
  if (const auto error = read_encoding(encoding->bytes); error != DecodeError::None) return error;
  return write_resource(resource);
}

} // namespace

DecodeError decode_pcf(Bytes file, GrowableArray<uint8_t> &resource) {
  resource.clear();
  PcfDecoder decoder(file);
  const auto error = decoder.run(resource);
  if (error != DecodeError::None) resource.clear();
  return error;
}

} // namespace undos::font::loader
