/* Cursor probe for the QEMU "cursor" smoke scenario (Tools/progman-smoke.py).
   Each step runs on one key from the harness, which checks the drawn pointer
   in screenshots between the steps. */
#include <userspace.h>
#include <windows.h>
#include <undosgui/extensions.h>

#include <stdarg.h>
#include <stdio.h>

static const RECT kClip = {200, 150, 400, 350};
static HWND window;
static int moves;
static LPARAM lastMove;
static BOOL awaitRelease;

static void say(const char *format, ...) {
  char line[160];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  (void)UD_SYS_PrintV1(line);
}

static BOOL fail(const char *step) {
  say("cursor probe: FAIL %s error=%lu", step, (unsigned long)GetLastError());
  PostQuitMessage(1);
  return FALSE;
}

static BOOL at(int x, int y) {
  POINT point = {0, 0};
  return GetCursorPos(&point) && point.x == x && point.y == y;
}

static BOOL clip_is(const RECT *expected) {
  RECT clip = {0, 0, 0, 0};
  return GetClipCursor(&clip) && clip.left == expected->left &&
         clip.top == expected->top && clip.right == expected->right &&
         clip.bottom == expected->bottom;
}

static BOOL fails_with(BOOL result, DWORD error) {
  return !result && GetLastError() == error;
}

static void drain(void) {
  MSG message;
  while (PeekMessage(&message, NULL, 0, 0, PM_REMOVE))
    DispatchMessage(&message);
}

static int warp_moves(int x, int y) {
  drain();
  moves = 0;
  if (!SetCursorPos(x, y))
    return -1;
  drain();
  return moves;
}

static BOOL start(void) {
  RECT screen = {0, 0, 0, 0};
  if (!fails_with(GetCursorPos(NULL), ERROR_INVALID_PARAMETER) ||
      !fails_with(GetClipCursor(NULL), ERROR_INVALID_PARAMETER))
    return fail("NULL arguments");
  if (!GetClipCursor(&screen))
    return fail("GetClipCursor");
  POINT client = {300, 250};
  if (!ScreenToClient(window, &client))
    return fail("ScreenToClient");
  const int first = warp_moves(300, 250);
  const LPARAM point = lastMove;
  const int repeat = warp_moves(300, 250);
  if (first != 1 || repeat != 0 || !at(300, 250) ||
      GET_X_LPARAM(point) != client.x || GET_Y_LPARAM(point) != client.y)
    return fail("warp");
  say("cursor probe: warp PASS screen=%ld,%ld,%ld,%ld moves=%d repeat=%d",
      (long)screen.left, (long)screen.top, (long)screen.right,
      (long)screen.bottom, first, repeat);
  return TRUE;
}

static BOOL step(WPARAM key) {
  POINT point = {0, 0};
  const RECT empty = {10, 10, 10, 20};
  const RECT inverted = {300, 300, 200, 200};
  switch (key) {
    case 'C':
      if (!ClipCursor(&kClip) || !clip_is(&kClip) || !at(300, 250))
        return fail("clip");
      if (!SetCursorPos(0, 0) || !at(200, 150) ||
          !SetCursorPos(1000, 1000) || !at(399, 349))
        return fail("clip warp");
      if (!fails_with(ClipCursor(&empty), ERROR_INVALID_PARAMETER) ||
          !fails_with(ClipCursor(&inverted), ERROR_INVALID_PARAMETER) ||
          !clip_is(&kClip))
        return fail("clip arguments");
      say("cursor probe: clip PASS");
      return TRUE;
    case 'P':
      if (!GetCursorPos(&point))
        return fail("GetCursorPos");
      if (point.x < kClip.left || point.x >= kClip.right ||
          point.y < kClip.top || point.y >= kClip.bottom)
        return fail("raw clip");
      say("cursor probe: raw clip PASS pos=%ld,%ld", (long)point.x,
          (long)point.y);
      return TRUE;
    case 'H':
      if (ShowCursor(FALSE) != -1)
        return fail("hide");
      say("cursor probe: hide PASS count=-1");
      return TRUE;
    case 'D':
      if (!ClipCursor(NULL) || clip_is(&kClip) || !SetCursorPos(50, 560) ||
          !at(50, 560))
        return fail("desktop");
      say("cursor probe: desktop PASS");
      return TRUE;
    case 'R':
      if (!SetCursorPos(300, 250) || !at(300, 250))
        return fail("return");
      say("cursor probe: return PASS");
      return TRUE;
    case 'S':
      if (ShowCursor(TRUE) != 0)
        return fail("show");
      say("cursor probe: show PASS count=0");
      return TRUE;
    case 'K':
      if (!ClipCursor(&kClip) || !clip_is(&kClip))
        return fail("reclip");
      awaitRelease = TRUE;
      say("cursor probe: reclip PASS");
      return TRUE;
    case 'X':
      if (!ClipCursor(&kClip) || !clip_is(&kClip))
        return fail("exit clip");
      say("cursor probe: exiting with clip");
      PostQuitMessage(0);
      return TRUE;
  }
  return TRUE;
}

/* USER releases the clip before it posts the deactivation, so it must be gone
   here, and the probe (now in the background) may not set a new one. */
static void deactivated(void) {
  if (!awaitRelease)
    return;
  awaitRelease = FALSE;
  if (clip_is(&kClip)) {
    fail("deactivation release");
    return;
  }
  say("cursor probe: deactivation release PASS");
  if (!fails_with(ClipCursor(&kClip), ERROR_ACCESS_DENIED) || clip_is(&kClip)) {
    fail("background clip");
    return;
  }
  say("cursor probe: background denied PASS");
}

static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wParam,
                                  LPARAM lParam) {
  if (message == WM_MOUSEMOVE) {
    ++moves;
    lastMove = lParam;
    return 0;
  }
  if (message == WM_KEYDOWN) {
    (void)step(wParam);
    return 0;
  }
  if (message == WM_ACTIVATE && LOWORD(wParam) == 0)
    deactivated();
  return DefWindowProc(hwnd, message, wParam, lParam);
}

int main(void) {
  WNDCLASS windowClass = {0};
  windowClass.lpfnWndProc = procedure;
  windowClass.hbrBackground = UNDOS_PALETTE_BRUSH(8);
  windowClass.lpszClassName = "CursorProbe";
  if (!RegisterClass(&windowClass))
    return fail("RegisterClass") ? 0 : 1;
  window = CreateWindow(windowClass.lpszClassName, "Cursor probe",
                        WS_VISIBLE | WS_OVERLAPPEDWINDOW, 100, 100, 500, 400,
                        NULL, NULL, NULL, NULL);
  if (!window)
    return fail("CreateWindow") ? 0 : 1;
  if (!start())
    return 1;
  MSG message;
  while (GetMessage(&message, NULL, 0, 0) > 0)
    DispatchMessage(&message);
  return (int)message.wParam;
}
