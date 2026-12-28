#include <windows.h>

#include <stdint.h>
#include <stdio.h>

enum {
  FrameWidth = 320,
  FrameHeight = 200,
  DisplayWidth = 640,
  DisplayHeight = 480,
};

struct IndexedBitmapInfo {
  BITMAPINFOHEADER header;
  RGBQUAD colors[256];
};

#define CHECK_STAGE(condition, name)                                           \
  do {                                                                         \
    if (!(condition)) {                                                        \
      failure = (name);                                                        \
      failureError = GetLastError();                                           \
      goto cleanup;                                                            \
    }                                                                          \
  } while (0)

int main(void) {
  struct IndexedBitmapInfo info = {0};
  RGBQUAD replacement[2] = {{0x19, 0x5a, 0xe1, 0},
                            {0xd3, 0xb7, 0x4e, 0}};
  DIBSECTION section = {0};
  HWND window = NULL;
  HDC windowDc = NULL;
  HDC memoryDc = NULL;
  HBITMAP bitmap = NULL;
  WNDCLASS windowClass = {0};
  HGDIOBJ previous = NULL;
  void *bits = NULL;
  const char *failure = NULL;
  DWORD failureError = ERROR_SUCCESS;
  DWORD elapsed = 0;
  int result = 1;

  info.header.biSize = sizeof(info.header);
  info.header.biWidth = FrameWidth;
  info.header.biHeight = -FrameHeight;
  info.header.biPlanes = 1;
  info.header.biBitCount = 8;
  info.header.biCompression = BI_RGB;
  info.header.biClrUsed = 256;
  for (uint32_t i = 0; i < 256; ++i) {
    info.colors[i].rgbRed = (BYTE)i;
    info.colors[i].rgbGreen = (BYTE)i;
    info.colors[i].rgbBlue = (BYTE)i;
  }

  bitmap = CreateDIBSection(
      NULL, (const BITMAPINFO *)&info, DIB_RGB_COLORS, &bits, 0, 0);
  CHECK_STAGE(bitmap && bits, "CreateDIBSection");
  CHECK_STAGE(GetObject(bitmap, sizeof(section), &section) == sizeof(section),
              "GetObject");
  CHECK_STAGE(section.dsBm.bmWidth == FrameWidth &&
                  section.dsBm.bmHeight == FrameHeight &&
                  section.dsBm.bmWidthBytes == FrameWidth &&
                  section.dsBm.bmBitsPixel == 8 && section.dsBm.bmBits == bits,
              "DIBSECTION layout");

  uint8_t *pixels = (uint8_t *)bits;
  for (uint32_t y = 0; y < FrameHeight; ++y)
    for (uint32_t x = 0; x < FrameWidth; ++x)
      pixels[y * FrameWidth + x] = (uint8_t)(x + 17 * y);
  pixels[50 * FrameWidth + 80] = 5;
  CHECK_STAGE(pixels[0] == 0 && pixels[1] == 1 && pixels[FrameWidth] == 17 &&
                  pixels[50 * FrameWidth + 80] == 5,
              "CPU pixel writes");

  memoryDc = CreateCompatibleDC(NULL);
  CHECK_STAGE(memoryDc != NULL, "CreateCompatibleDC");
  previous = SelectObject(memoryDc, bitmap);
  CHECK_STAGE(previous != NULL, "SelectObject");
  CHECK_STAGE(SetDIBColorTable(memoryDc, 0, 256, info.colors) == 256,
              "initial palette");
  CHECK_STAGE(SetDIBColorTable(memoryDc, 5, 2, replacement) == 2,
              "palette replacement");

  windowClass.lpfnWndProc = DefWindowProc;
  windowClass.lpszClassName = "GfxDibProbeWindow";
  CHECK_STAGE(RegisterClass(&windowClass), "RegisterClass");
  window = CreateWindow(windowClass.lpszClassName, "Indexed DIB probe",
                        WS_VISIBLE | WS_OVERLAPPEDWINDOW, 0, 0,
                        DisplayWidth, DisplayHeight, NULL, NULL, NULL, NULL);
  CHECK_STAGE(window != NULL, "CreateWindow");
  windowDc = GetDC(window);
  CHECK_STAGE(windowDc != NULL, "GetDC");
  CHECK_STAGE(SetStretchBltMode(windowDc, COLORONCOLOR) == BLACKONWHITE,
              "SetStretchBltMode");

  CHECK_STAGE(!StretchBlt(NULL, 0, 0, 1, 1, memoryDc, 0, 0, 1, 1, SRCCOPY) &&
                  GetLastError() == ERROR_INVALID_HANDLE,
              "invalid destination handle");
  CHECK_STAGE(!StretchBlt(windowDc, 0, 0, 1, 1, NULL, 0, 0, 1, 1, SRCCOPY) &&
                  GetLastError() == ERROR_INVALID_HANDLE,
              "invalid source handle");

  const DWORD start = GetTickCount();
  CHECK_STAGE(StretchBlt(windowDc, 0, 0, DisplayWidth, 380, memoryDc, 0, 0,
                         FrameWidth, FrameHeight, SRCCOPY),
              "upscale presentation");
  CHECK_STAGE(StretchBlt(windowDc, -8, 380, 176, 100, memoryDc, 0, 0,
                         FrameWidth, FrameHeight, SRCCOPY),
              "clipped downscale presentation");
  elapsed = GetTickCount() - start;

  info.header.biWidth = 4096;
  info.header.biHeight = 4097;
  CHECK_STAGE(CreateDIBSection(
                  NULL, (const BITMAPINFO *)&info, DIB_RGB_COLORS, &bits, 0,
                  0) == NULL &&
                  GetLastError() == ERROR_INVALID_PARAMETER,
              "DIB allocation limit");
  info.header.biWidth = FrameWidth;
  info.header.biHeight = -FrameHeight;

  CHECK_STAGE(!DeleteObject(bitmap) &&
                  GetLastError() == ERROR_INVALID_PARAMETER,
              "selected bitmap deletion");
  Sleep(1000);
  result = 0;

cleanup:
  if (memoryDc && previous) {
    if (SelectObject(memoryDc, previous) != bitmap && !failure)
      failure = "DIB deselection";
  }
  if (memoryDc && !DeleteDC(memoryDc) && !failure)
    failure = "DeleteDC";
  if (bitmap && !DeleteObject(bitmap) && !failure)
    failure = "DeleteObject";
  if (windowDc && !ReleaseDC(window, windowDc) && !failure)
    failure = "ReleaseDC";
  if (window && !DestroyWindow(window) && !failure)
    failure = "DestroyWindow";

  if (failure) {
    printf("DibProbe: FAIL %s error=%lu\n", failure,
           (unsigned long)failureError);
    return 1;
  }
  printf("DibProbe: PASS frame=320x200x8 display=640x480 elapsed_ms=%lu\n",
         (unsigned long)elapsed);
  return result;
}
