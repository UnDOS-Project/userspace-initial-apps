#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <userspace.h>

namespace {
constexpr const char *kDefaultPath = "/SHOT.BMP";
constexpr uint32_t kBandRows = 16;
constexpr uint32_t kMaxDimension = 16384;

void put16(uint8_t *p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void put32(uint8_t *p, uint32_t v) {
  put16(p, v);
  put16(p + 2, v >> 16);
}

bool write_all(HANDLE handle, const uint8_t *data, uint32_t size) {
  uint32_t offset = 0;
  while (offset < size) {
    uint32_t transferred = 0;
    const auto status = UD_SYS_WriteV1(handle, data + offset, size - offset, &transferred);
    if (status != SyscallReturnCode_OKAY || !transferred || transferred > size - offset) return false;
    offset += transferred;
  }
  return true;
}

// BITMAPFILEHEADER + BITMAPINFOHEADER for a bottom-up 24-bit image.
void make_header(uint8_t (&header)[54], uint32_t width, uint32_t height, uint32_t imageSize) {
  memset(header, 0, sizeof(header));
  header[0] = 'B';
  header[1] = 'M';
  put32(header + 2, sizeof(header) + imageSize);
  put32(header + 10, sizeof(header));
  put32(header + 14, 40);
  put32(header + 18, width);
  put32(header + 22, height);
  put16(header + 26, 1);
  put16(header + 28, 24);
  put32(header + 34, imageSize);
  put32(header + 38, 2835);
  put32(header + 42, 2835);
}

struct Capture {
  uint32_t screen = 0;
  uint32_t memory = 0;
  uint32_t bitmap = 0;
  HANDLE file = 0;
  bool fileOpen = false;
  uint8_t *band = nullptr;
  uint8_t *outputBand = nullptr;

  ~Capture() {
    if (fileOpen) (void) UD_SYS_CloseV1(file);
    if (memory) (void) UD_SYS_DeleteDCV1(memory);
    if (bitmap) (void) UD_SYS_DeleteObjectV1(bitmap);
    if (screen) (void) UD_SYS_DeleteDCV1(screen);
    free(band);
    free(outputBand);
  }
};

int fail(const char *what, uint32_t status) {
  fprintf(stderr, "scrnshot: %s failed (status %u)\n", what, static_cast<unsigned>(status));
  return 1;
}
} // namespace

extern "C" int main(int argc, char **argv) {
  if (argc > 2) {
    fputs("usage: scrnshot [path]\n", stderr);
    return 2;
  }
  const char *path = argc == 2 ? argv[1] : kDefaultPath;

  Capture capture;
  auto status = UD_SYS_CreateDCV1("", "", DCInitFlags_Primary, &capture.screen);
  if (status != SyscallReturnCode_OKAY) {
    capture.screen = 0;
    fputs("scrnshot: no active display\n", stderr);
    return 1;
  }

  struct DeviceCaps caps = {};
  status = UD_SYS_GetDeviceCapsV1(capture.screen, &caps);
  if (status != SyscallReturnCode_OKAY) return fail("GetDeviceCaps", status);
  const uint32_t width = caps.width;
  const uint32_t height = caps.height;
  if (!width || !height || width > kMaxDimension || height > kMaxDimension) {
    fputs("scrnshot: unsupported display size\n", stderr);
    return 1;
  }

  const uint32_t bandRows = height < kBandRows ? height : kBandRows;
  const uint32_t srcPitch = width * 3;
  const uint32_t dstPitch = (srcPitch + 3) & ~3u;
  const uint64_t imageSize = static_cast<uint64_t>(dstPitch) * height;
  if (imageSize > 0xFFFFFFFFull - 54) {
    fputs("scrnshot: image too large\n", stderr);
    return 1;
  }

  capture.band = static_cast<uint8_t *>(malloc(static_cast<size_t>(srcPitch) * bandRows));
  capture.outputBand = static_cast<uint8_t *>(malloc(static_cast<size_t>(dstPitch) * bandRows));
  if (!capture.band || !capture.outputBand) {
    fputs("scrnshot: out of memory\n", stderr);
    return 1;
  }

  status = UD_SYS_CreateDCV1("", "", DCInitFlags_Memory, &capture.memory);
  if (status != SyscallReturnCode_OKAY) {
    capture.memory = 0;
    return fail("CreateDC(memory)", status);
  }
  status = UD_SYS_CreateBitmapV1(width, bandRows, PixelFormat_RGB24, nullptr, 0, &capture.bitmap);
  if (status != SyscallReturnCode_OKAY) {
    capture.bitmap = 0;
    return fail("CreateBitmap", status);
  }
  status = UD_SYS_SelectObjectV1(capture.memory, capture.bitmap);
  if (status != SyscallReturnCode_OKAY) return fail("SelectObject", status);

  status = UD_SYS_OpenV1(path, static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create | FileOpenMode_Exclusive),
                         &capture.file);
  if (status != SyscallReturnCode_OKAY) {
    fputs("scrnshot: cannot create output; use a new 8.3 filename on a writable volume\n", stderr);
    return fail("open output file", status);
  }
  capture.fileOpen = true;

  uint8_t header[54];
  make_header(header, width, height, static_cast<uint32_t>(imageSize));
  bool okay = write_all(capture.file, header, sizeof(header));

  // BMP rows run bottom-up, so copy bands from the bottom of the screen.
  for (uint32_t bottom = height; okay && bottom > 0;) {
    const uint32_t rows = bottom < bandRows ? bottom : bandRows;
    const uint32_t top = bottom - rows;
    status = UD_SYS_BitBltV1(capture.memory, 0, 0, width, rows, capture.screen, 0, static_cast<int32_t>(top), RasterOp_SRCCOPY);
    if (status != SyscallReturnCode_OKAY) return fail("BitBlt (screen read-back)", status);
    uint32_t size = srcPitch * bandRows;
    status = UD_SYS_GetBitmapBitsV1(capture.bitmap, capture.band, &size);
    if (status != SyscallReturnCode_OKAY || size < srcPitch * rows) return fail("GetBitmapBits", status);

    for (uint32_t r = 0; r < rows; ++r) {
      uint8_t *row = capture.outputBand + static_cast<size_t>(r) * dstPitch;
      memcpy(row, capture.band + static_cast<size_t>(rows - 1 - r) * srcPitch, srcPitch);
      memset(row + srcPitch, 0, dstPitch - srcPitch);
    }
    okay = write_all(capture.file, capture.outputBand, dstPitch * rows);
    bottom = top;
  }
  if (!okay) {
    fputs("scrnshot: write error; output is incomplete\n", stderr);
    return 1;
  }

  capture.fileOpen = false;
  if (UD_SYS_CloseV1(capture.file) != SyscallReturnCode_OKAY) {
    fputs("scrnshot: close error; output may be incomplete\n", stderr);
    return 1;
  }
  printf("scrnshot: saved %ux%u to %s\n", static_cast<unsigned>(width), static_cast<unsigned>(height), path);
  return 0;
}
