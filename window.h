// window.h - a window you draw into pixel by pixel, with input, timing and
// pictures. Header-only, Windows only, no dependencies.
//
//   #include "window.h"
//
//   int main() {
//     openWindow(320, 180, "My game", 4);     // 320x180 pixels, window 4x bigger
//     setTargetFPS(60);
//     while (windowOpen()) {
//       float dt = getDeltaTime();
//       if (isKeyPressed(VK_ESCAPE)) break;
//       clearScreen(rgb(20, 20, 30));
//       putPixel(10, 10, rgb(255, 0, 0));
//       drawScreen();
//     }
//     closeWindow();
//   }
//
// Build (MinGW): g++ -std=c++17 -O2 main.cpp -o game.exe -lgdi32
//                add -mwindows to hide the console window.
// Build (MSVC):  cl /std:c++17 /O2 main.cpp user32.lib gdi32.lib
//
// ------------------------------------------------------------------ API
// Window   openWindow(w, h, title, scale)  closeWindow()  windowOpen()
//          drawScreen()                    setWindowTitle(utf8)
//          setWindowIcon("icon.png"/.ico)  setFullscreen(on)  toggleFullscreen()
//          isFullscreen()  enableFullscreenKeys(on)  isWindowFocused()
//          isWindowMinimized()
// Pixels   rgb(r,g,b)  rgba(r,g,b,a)  putPixel  getPixel  blendPixel
//          clearScreen(color)  fillRect(x,y,w,h,color)
//          screenBuffer()  screenWidth()  screenHeight()
// Keyboard isKeyDown(vk)  isKeyPressed(vk)  isKeyReleased(vk)  getTypedText()
// Mouse    getMousePosition(x,y)  setMousePosition(x,y)  isMouseInWindow()
//          getMouseDelta(dx,dy)  getMouseWheel()
//          isMouseDown(b)  isMousePressed(b)  isMouseReleased(b)
//          hideCursor()  showCursor()  lockCursor(on)  unlockCursor()
// Time     getTime()  getDeltaTime()  setTargetFPS(fps)  getFPS()
// Pictures loadPicture(path)  drawPicture(pic, x, y [, w, h])
//          drawPictureRegion(pic, sx,sy,sw,sh, x,y,w,h)
//          drawPicture("file.png", x, y [, w, h])   (loads once, cached)
//
// Notes
// - Colors are 0x00RRGGBB. Use rgb(r,g,b), NOT the Windows RGB() macro
//   (which stores blue and red the other way round).
// - Keys use Windows virtual-key codes: 'A'..'Z' (uppercase), '0'..'9',
//   VK_SPACE, VK_ESCAPE, VK_LEFT, VK_F1, VK_LSHIFT, VK_RCONTROL, ...
// - Input is updated once per frame inside drawScreen(). Pressed/released,
//   mouse delta, wheel and typed text describe what happened since the
//   previous drawScreen().
// - Strings (titles, file paths, typed text) are UTF-8, so Arabic works.
// - The window is DPI-aware: one scale step = one real screen pixel, so the
//   image stays sharp on high-DPI (125%/150%) screens.
// - F11 and Alt+Enter toggle borderless fullscreen; the image keeps its
//   aspect ratio with black bars. Alt+F4 closes the window as usual.
// - Exe icon in Explorer: compile a resource with `1 ICON "app.ico"`
//   (windres app.rc -O coff -o app.res, then add app.res to the g++ line);
//   the window then uses that icon automatically.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <wincodec.h>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

enum MouseButton { MOUSE_LEFT = 0, MOUSE_RIGHT, MOUSE_MIDDLE, MOUSE_X1, MOUSE_X2 };

// A loaded picture. pixels are 0xAARRGGBB (alpha 255 = solid, 0 = invisible).
struct Picture {
  int width  = 0;
  int height = 0;
  std::vector<uint32_t> pixels;

  bool loaded() const { return width > 0 && height > 0; }
  uint32_t at(int x, int y) const { return pixels[size_t(y) * width + x]; }
};

namespace window_detail {
  // ---------------------------------------------------------------- state
  inline HWND       hwnd    = nullptr;
  inline uint32_t*  buffer  = nullptr;
  inline int        width   = 0;
  inline int        height  = 0;
  inline bool       running = false;
  inline BITMAPINFO bmi     = {};
  inline bool       classRegistered = false;
  inline const wchar_t* className = L"WindowHClass";

  // keyboard (virtual-key codes 0..255)
  inline bool keyDown[256]     = {};
  inline bool keyPressed[256]  = {};
  inline bool keyReleased[256] = {};
  inline std::string typedText;
  inline wchar_t highSurrogate = 0;

  // mouse
  inline int   deltaX = 0, deltaY = 0;
  inline float wheel  = 0;
  inline bool  down[5]     = {};
  inline bool  pressed[5]  = {};
  inline bool  released[5] = {};
  inline bool  cursorHidden = false;
  inline bool  cursorLocked = false;
  inline bool  clipped      = false;

  // fullscreen
  inline bool            fullscreen = false;
  inline bool            fullscreenKeys = true;
  inline WINDOWPLACEMENT savedPlacement = {};

  // icons set with setWindowIcon (freed when replaced or on close)
  inline HICON iconBig   = nullptr;
  inline HICON iconSmall = nullptr;

  // time
  inline LARGE_INTEGER qpcFreq  = {};
  inline LARGE_INTEGER qpcStart = {};
  inline double lastFrame  = 0;
  inline double deltaTime  = 0;
  inline double frameTarget = 0;   // seconds per frame, 0 = unlimited
  inline double fps = 0;
  inline bool   fineTimer = false;

  typedef UINT (WINAPI *TimePeriodFn)(UINT);
  inline TimePeriodFn timeBeginPeriodFn = nullptr;
  inline TimePeriodFn timeEndPeriodFn   = nullptr;

  // pictures
  inline std::unordered_map<std::string, Picture> pictureCache;

  // ---------------------------------------------------------------- helpers
  inline std::wstring toWide(const char* s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) {   // not valid UTF-8: treat it as the system code page
      cp = CP_ACP;
      n = MultiByteToWideChar(cp, 0, s, -1, nullptr, 0);
      if (n <= 0) return L"";
    }
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(cp, 0, s, -1, &w[0], n);
    w.resize(size_t(n) - 1);
    return w;
  }

  inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
      out += char(cp);
    } else if (cp < 0x800) {
      out += char(0xC0 | (cp >> 6));
      out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += char(0xE0 | (cp >> 12));
      out += char(0x80 | ((cp >> 6) & 0x3F));
      out += char(0x80 | (cp & 0x3F));
    } else {
      out += char(0xF0 | (cp >> 18));
      out += char(0x80 | ((cp >> 12) & 0x3F));
      out += char(0x80 | ((cp >> 6) & 0x3F));
      out += char(0x80 | (cp & 0x3F));
    }
  }

  inline double now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart - qpcStart.QuadPart) / double(qpcFreq.QuadPart);
  }

  inline bool focused() { return hwnd && GetForegroundWindow() == hwnd; }

  inline void freeIcons() {
    if (iconBig)   DestroyIcon(iconBig);
    if (iconSmall) DestroyIcon(iconSmall);
    iconBig = iconSmall = nullptr;
  }

  // Sharp image on high-DPI screens (otherwise Windows blurs the window).
  inline void makeDpiAware() {
    static bool done = false;
    if (done) return;
    done = true;
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) return;
    typedef BOOL (WINAPI *CtxFn)(HANDLE);
    typedef BOOL (WINAPI *OldFn)();
    auto ctx = reinterpret_cast<CtxFn>(reinterpret_cast<void*>(
      GetProcAddress(user, "SetProcessDpiAwarenessContext")));
    if (ctx && ctx(reinterpret_cast<HANDLE>(-4))) return;   // per-monitor v2 (Win10+)
    auto old = reinterpret_cast<OldFn>(reinterpret_cast<void*>(
      GetProcAddress(user, "SetProcessDPIAware")));
    if (old) old();
  }

  // 1 ms sleep precision for setTargetFPS (default is ~15.6 ms).
  inline void beginFineTimer() {
    if (fineTimer) return;
    if (!timeBeginPeriodFn) {
      HMODULE mm = LoadLibraryW(L"winmm.dll");
      if (!mm) return;
      timeBeginPeriodFn = reinterpret_cast<TimePeriodFn>(reinterpret_cast<void*>(
        GetProcAddress(mm, "timeBeginPeriod")));
      timeEndPeriodFn = reinterpret_cast<TimePeriodFn>(reinterpret_cast<void*>(
        GetProcAddress(mm, "timeEndPeriod")));
    }
    if (timeBeginPeriodFn && timeEndPeriodFn) {
      timeBeginPeriodFn(1);
      fineTimer = true;
    }
  }

  inline void endFineTimer() {
    if (fineTimer && timeEndPeriodFn) timeEndPeriodFn(1);
    fineTimer = false;
  }

  // Where the image goes inside the window: as large as possible with the
  // buffer's aspect ratio, centered, black bars around it.
  inline RECT viewport() {
    RECT r = {0, 0, 0, 0};
    if (!hwnd) return r;
    GetClientRect(hwnd, &r);
    int cw = r.right, ch = r.bottom;
    if (cw <= 0 || ch <= 0 || width <= 0 || height <= 0) return {0, 0, 0, 0};
    int vw = cw;
    int vh = int((long long)cw * height / width);
    if (vh > ch) {
      vh = ch;
      vw = int((long long)ch * width / height);
    }
    int x = (cw - vw) / 2, y = (ch - vh) / 2;
    return {x, y, x + vw, y + vh};
  }

  inline void blit() {
    if (!hwnd || !buffer) return;
    RECT v = viewport();
    if (v.right <= v.left || v.bottom <= v.top) return;   // minimized
    HDC dc = GetDC(hwnd);
    RECT r;
    GetClientRect(hwnd, &r);
    if (v.top > 0)        PatBlt(dc, 0, 0, r.right, v.top, BLACKNESS);
    if (v.bottom < r.bottom) PatBlt(dc, 0, v.bottom, r.right, r.bottom - v.bottom, BLACKNESS);
    if (v.left > 0)       PatBlt(dc, 0, v.top, v.left, v.bottom - v.top, BLACKNESS);
    if (v.right < r.right) PatBlt(dc, v.right, v.top, r.right - v.right, v.bottom - v.top, BLACKNESS);
    SetStretchBltMode(dc, COLORONCOLOR);   // nearest-neighbor: sharp pixels
    StretchDIBits(dc, v.left, v.top, v.right - v.left, v.bottom - v.top,
                  0, 0, width, height, buffer, &bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
  }

  inline void setFullscreen(bool on) {
    if (!hwnd || on == fullscreen) return;
    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    if (on) {
      MONITORINFO mi = {};
      mi.cbSize = sizeof(mi);
      savedPlacement = {};
      savedPlacement.length = sizeof(savedPlacement);
      if (!GetWindowPlacement(hwnd, &savedPlacement) ||
          !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
        return;
      SetWindowLongW(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
      SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                   mi.rcMonitor.right - mi.rcMonitor.left,
                   mi.rcMonitor.bottom - mi.rcMonitor.top,
                   SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
      SetWindowLongW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
      SetWindowPlacement(hwnd, &savedPlacement);
      SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                   SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    fullscreen = on;
  }

  inline void refreshCursor() {
    if (!hwnd) return;
    POINT p;
    GetCursorPos(&p);
    if (WindowFromPoint(p) != hwnd) return;
    ScreenToClient(hwnd, &p);
    RECT r;
    GetClientRect(hwnd, &r);
    if (PtInRect(&r, p))
      SetCursor((cursorHidden || cursorLocked) ? nullptr : LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
  }

  inline void unclip() {
    if (clipped) {
      ClipCursor(nullptr);
      clipped = false;
    }
  }

  // While locked and focused: keep the cursor centered and inside the window.
  inline void applyLock() {
    if (!(cursorLocked && focused())) {
      unclip();
      return;
    }
    RECT r;
    GetClientRect(hwnd, &r);
    POINT tl = {r.left, r.top}, br = {r.right, r.bottom};
    ClientToScreen(hwnd, &tl);
    ClientToScreen(hwnd, &br);
    RECT clip = {tl.x, tl.y, br.x, br.y};
    ClipCursor(&clip);
    clipped = true;
    SetCursorPos((tl.x + br.x) / 2, (tl.y + br.y) / 2);
  }

  inline void setButton(int b, bool isDown) {
    if (isDown && !down[b]) pressed[b] = true;
    if (!isDown && down[b]) released[b] = true;
    down[b] = isDown;
    if (isDown) {
      SetCapture(hwnd);   // still get the release if it happens outside the window
    } else {
      bool any = false;
      for (bool d : down) any = any || d;
      if (!any) ReleaseCapture();
    }
  }

  inline void setKey(int vk, bool isDown) {
    if (vk <= 0 || vk > 255) return;
    if (isDown && !keyDown[vk]) keyPressed[vk] = true;
    if (!isDown && keyDown[vk]) keyReleased[vk] = true;
    keyDown[vk] = isDown;
  }

  // Also records the left/right versions of Shift, Ctrl and Alt.
  inline void keyMessage(WPARAM wp, LPARAM lp, bool isDown) {
    int vk = int(wp);
    setKey(vk, isDown);
    UINT scan = UINT(lp >> 16) & 0xFF;
    bool extended = (lp >> 24) & 1;
    if (vk == VK_SHIFT)        setKey(int(MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX)), isDown);
    else if (vk == VK_CONTROL) setKey(extended ? VK_RCONTROL : VK_LCONTROL, isDown);
    else if (vk == VK_MENU)    setKey(extended ? VK_RMENU : VK_LMENU, isDown);
  }

  inline void releaseAllInput() {
    for (int vk = 0; vk < 256; ++vk) setKey(vk, false);
    for (int b = 0; b < 5; ++b)
      if (down[b]) { down[b] = false; released[b] = true; }
    ReleaseCapture();
  }

  inline LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLOSE:
      running = false;
      DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      running = false;
      unclip();
      return 0;
    case WM_NCDESTROY:
      if (h == hwnd) hwnd = nullptr;
      break;

    case WM_ERASEBKGND:
      return 1;   // we paint everything ourselves; avoids flicker
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      blit();
      EndPaint(h, &ps);
      return 0;
    }

    case WM_DPICHANGED: {   // moved to a monitor with different scaling
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      if (!fullscreen)
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }

    // keyboard
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      keyMessage(wp, lp, true);
      if (fullscreenKeys && !(lp & (1 << 30))) {   // bit 30: auto-repeat
        bool alt = (lp >> 29) & 1;
        if (wp == VK_F11 || (alt && wp == VK_RETURN)) {
          setFullscreen(!fullscreen);
          return 0;
        }
      }
      break;   // DefWindowProc still handles Alt+F4
    case WM_KEYUP:
    case WM_SYSKEYUP:
      keyMessage(wp, lp, false);
      break;
    case WM_CHAR: {
      wchar_t c = wchar_t(wp);
      if (c >= 0xD800 && c <= 0xDBFF) { highSurrogate = c; return 0; }
      uint32_t cp = c;
      if (c >= 0xDC00 && c <= 0xDFFF) {
        if (!highSurrogate) return 0;
        cp = 0x10000 + ((uint32_t(highSurrogate) - 0xD800) << 10) + (c - 0xDC00);
      }
      highSurrogate = 0;
      if (cp >= 32 && cp != 127) appendUtf8(typedText, cp);
      return 0;
    }

    // mouse
    case WM_LBUTTONDOWN: setButton(MOUSE_LEFT,   true);  return 0;
    case WM_LBUTTONUP:   setButton(MOUSE_LEFT,   false); return 0;
    case WM_RBUTTONDOWN: setButton(MOUSE_RIGHT,  true);  return 0;
    case WM_RBUTTONUP:   setButton(MOUSE_RIGHT,  false); return 0;
    case WM_MBUTTONDOWN: setButton(MOUSE_MIDDLE, true);  return 0;
    case WM_MBUTTONUP:   setButton(MOUSE_MIDDLE, false); return 0;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
      setButton(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? MOUSE_X1 : MOUSE_X2, msg == WM_XBUTTONDOWN);
      return TRUE;
    case WM_MOUSEWHEEL:
      wheel += GET_WHEEL_DELTA_WPARAM(wp) / float(WHEEL_DELTA);
      return 0;

    case WM_INPUT: {
      // Raw mouse movement: not limited by the screen edge or the cursor
      // lock, no pointer acceleration - right for camera control.
      RAWINPUT ri;
      UINT size = sizeof(ri);
      if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT,
                          &ri, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
          ri.header.dwType == RIM_TYPEMOUSE &&
          !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
        deltaX += ri.data.mouse.lLastX;
        deltaY += ri.data.mouse.lLastY;
      }
      break;   // DefWindowProc must still see WM_INPUT
    }

    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT && (cursorHidden || cursorLocked)) {
        SetCursor(nullptr);
        return TRUE;
      }
      break;

    case WM_KILLFOCUS:
      // alt-tab etc.: nothing stays "held", cursor is freed
      releaseAllInput();
      unclip();
      break;

    case WM_SYSCOMMAND:
      // A lone Alt or F10 press would open the (empty) window menu and freeze
      // the game loop until pressed again. Alt+Space still opens the menu.
      if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) return 0;
      break;
    }
    return DefWindowProcW(h, msg, wp, lp);
  }

  inline HICON loadResourceIcon(HINSTANCE inst, int metricX, int metricY) {
    return static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                         GetSystemMetrics(metricX), GetSystemMetrics(metricY),
                                         LR_DEFAULTCOLOR | LR_SHARED));
  }

  inline bool readFile(const char* path, std::vector<BYTE>& data) {
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) return false;
    BYTE chunk[8192];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof(chunk), f)) > 0)
      data.insert(data.end(), chunk, chunk + n);
    std::fclose(f);
    return true;
  }

  // Icon of size cx x cy from a .ico or .png file.
  inline HICON loadIconFile(const char* path, int cx, int cy) {
    std::wstring w = toWide(path);
    HICON h = static_cast<HICON>(LoadImageW(nullptr, w.c_str(), IMAGE_ICON, cx, cy, LR_LOADFROMFILE));
    if (h) return h;
    std::vector<BYTE> data;
    if (!readFile(path, data)) return nullptr;
    static const BYTE pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (data.size() < 8 || std::memcmp(data.data(), pngSig, 8) != 0) return nullptr;
    return CreateIconFromResourceEx(data.data(), DWORD(data.size()), TRUE, 0x00030000,
                                    cx, cy, LR_DEFAULTCOLOR);
  }

  // ---------------------------------------------------------------- pictures (WIC)
  // GUIDs defined here so no extra library is needed.
  inline const GUID wicFactoryClsid =
    {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
  inline const GUID wicFactoryIid =
    {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
  inline const GUID wicFormatBGRA =
    {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0f}};

  inline IWICImagingFactory* wicFactory() {
    static IWICImagingFactory* factory = nullptr;
    static bool tried = false;
    if (factory || tried) return factory;
    tried = true;
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    if (!ole) return nullptr;
    typedef HRESULT (WINAPI *InitFn)(LPVOID, DWORD);
    typedef HRESULT (WINAPI *CreateFn)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
    auto init   = reinterpret_cast<InitFn>(reinterpret_cast<void*>(GetProcAddress(ole, "CoInitializeEx")));
    auto create = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(ole, "CoCreateInstance")));
    if (!init || !create) return nullptr;
    init(nullptr, COINIT_MULTITHREADED);   // "already initialized" is fine
    create(wicFactoryClsid, nullptr, CLSCTX_INPROC_SERVER, wicFactoryIid,
           reinterpret_cast<void**>(&factory));
    return factory;
  }

  inline uint32_t blend(uint32_t dst, uint32_t src) {
    uint32_t a = src >> 24;
    if (a == 255) return src & 0xFFFFFF;
    if (a == 0)   return dst;
    uint32_t ia = 255 - a;
    uint32_t r = (((src >> 16) & 255) * a + ((dst >> 16) & 255) * ia) / 255;
    uint32_t g = (((src >> 8)  & 255) * a + ((dst >> 8)  & 255) * ia) / 255;
    uint32_t b = (( src        & 255) * a + ( dst        & 255) * ia) / 255;
    return (r << 16) | (g << 8) | b;
  }
}

// Old name, so code written for pixelwin.h (pixelwin_detail::width etc.) still works.
namespace pixelwin_detail = window_detail;

// ------------------------------------------------------------------ colors

inline int clampByte(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

// Pack a color. Values are clamped to 0..255, so too-bright math can't wrap
// around into a wrong color.
inline uint32_t rgb(int r, int g, int b) {
  return (uint32_t(clampByte(r)) << 16) | (uint32_t(clampByte(g)) << 8) | uint32_t(clampByte(b));
}

// Color with transparency for blendPixel / pictures. a: 255 = solid, 0 = invisible.
inline uint32_t rgba(int r, int g, int b, int a) {
  return (uint32_t(clampByte(a)) << 24) | rgb(r, g, b);
}

// ------------------------------------------------------------------ window

// Open the window. w x h is the pixel buffer you draw into; scale makes the
// window bigger (each pixel becomes scale x scale screen pixels).
// Returns false if the window couldn't be created.
inline bool openWindow(int w, int h, const char* title = "window", int scale = 1) {
  using namespace window_detail;
  if (hwnd || buffer) {   // already open: start fresh
    if (hwnd) DestroyWindow(hwnd);
    std::free(buffer);
    buffer = nullptr;
  }
  if (w <= 0 || h <= 0) return false;
  if (scale < 1) scale = 1;

  makeDpiAware();
  width  = w;
  height = h;
  buffer = static_cast<uint32_t*>(std::calloc(size_t(w) * h, sizeof(uint32_t)));
  if (!buffer) return false;

  HINSTANCE inst = GetModuleHandleW(nullptr);
  if (!classRegistered) {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_OWNDC;
    wc.lpfnWndProc   = wndProc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon         = loadResourceIcon(inst, SM_CXICON, SM_CYICON);       // exe icon, if any
    wc.hIconSm       = loadResourceIcon(inst, SM_CXSMICON, SM_CYSMICON);
    wc.lpszClassName = className;
    classRegistered = RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }

  RECT r = {0, 0, w * scale, h * scale};
  AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  hwnd = CreateWindowExW(0, className, toWide(title).c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                         nullptr, nullptr, inst, nullptr);
  if (!hwnd) {
    std::free(buffer);
    buffer = nullptr;
    return false;
  }

  bmi = {};
  bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth       = w;
  bmi.bmiHeader.biHeight      = -h;   // top-down: y = 0 is the top row
  bmi.bmiHeader.biPlanes      = 1;
  bmi.bmiHeader.biBitCount    = 32;
  bmi.bmiHeader.biCompression = BI_RGB;

  RAWINPUTDEVICE rid = {};
  rid.usUsagePage = 0x01;   // generic desktop
  rid.usUsage     = 0x02;   // mouse
  rid.hwndTarget  = hwnd;
  RegisterRawInputDevices(&rid, 1, sizeof(rid));

  // reset input and time
  std::memset(keyDown, 0, sizeof(keyDown));
  std::memset(keyPressed, 0, sizeof(keyPressed));
  std::memset(keyReleased, 0, sizeof(keyReleased));
  std::memset(down, 0, sizeof(down));
  std::memset(pressed, 0, sizeof(pressed));
  std::memset(released, 0, sizeof(released));
  typedText.clear();
  deltaX = deltaY = 0;
  wheel = 0;
  fullscreen = false;
  QueryPerformanceFrequency(&qpcFreq);
  QueryPerformanceCounter(&qpcStart);
  lastFrame = 0;
  deltaTime = 0;
  fps = 0;

  running = true;
  return true;
}

// False once the window was closed (X button, Alt+F4, closeWindow()).
inline bool windowOpen() { return window_detail::running; }

// Show the buffer on screen, wait for the target FPS (if set), then collect
// input for the next frame. Call once per frame.
inline void drawScreen() {
  using namespace window_detail;
  if (running) blit();

  // frame limit: sleep most of the wait, spin the last moment for accuracy
  if (frameTarget > 0) {
    double end = lastFrame + frameTarget;
    for (;;) {
      double left = end - now();
      if (left <= 0) break;
      if (left > 0.002) Sleep(DWORD((left - 0.0015) * 1000));
      else Sleep(0);
    }
  }
  // don't burn a whole CPU core while minimized
  if (hwnd && IsIconic(hwnd)) Sleep(10);

  // new frame: clear per-frame input, then read everything that happened
  std::memset(keyPressed, 0, sizeof(keyPressed));
  std::memset(keyReleased, 0, sizeof(keyReleased));
  std::memset(pressed, 0, sizeof(pressed));
  std::memset(released, 0, sizeof(released));
  typedText.clear();
  deltaX = deltaY = 0;
  wheel = 0;

  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (running) applyLock();

  double t = now();
  deltaTime = t - lastFrame;
  lastFrame = t;
  if (deltaTime > 0) fps = fps == 0 ? 1 / deltaTime : fps * 0.9 + (1 / deltaTime) * 0.1;
}

// Close the window and free everything. Safe to call more than once.
inline void closeWindow() {
  using namespace window_detail;
  unclip();
  if (hwnd) DestroyWindow(hwnd);
  hwnd = nullptr;
  running = false;
  freeIcons();
  pictureCache.clear();
  std::free(buffer);
  buffer = nullptr;
  endFineTimer();
  frameTarget = 0;
}

// Window title (UTF-8, Arabic works).
inline void setWindowTitle(const char* title) {
  if (window_detail::hwnd) SetWindowTextW(window_detail::hwnd, window_detail::toWide(title).c_str());
}
inline void setWindowTitle(const std::string& title) { setWindowTitle(title.c_str()); }

// Title bar / taskbar icon from a .png or .ico file. For a crisp result use a
// square PNG of 256x256. Returns false if the file couldn't be loaded.
inline bool setWindowIcon(const char* path) {
  using namespace window_detail;
  if (!hwnd) return false;
  HICON big   = loadIconFile(path, GetSystemMetrics(SM_CXICON),   GetSystemMetrics(SM_CYICON));
  HICON small = loadIconFile(path, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
  if (!big || !small) {
    if (big)   DestroyIcon(big);
    if (small) DestroyIcon(small);
    return false;
  }
  SendMessageW(hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(big));
  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
  freeIcons();
  iconBig   = big;
  iconSmall = small;
  return true;
}

// Borderless fullscreen on the window's monitor.
inline void setFullscreen(bool on)  { window_detail::setFullscreen(on); }
inline void toggleFullscreen()      { window_detail::setFullscreen(!window_detail::fullscreen); }
inline bool isFullscreen()          { return window_detail::fullscreen; }
// F11 / Alt+Enter toggle fullscreen; turn off if you want those keys yourself.
inline void enableFullscreenKeys(bool on) { window_detail::fullscreenKeys = on; }
inline void enableF11Fullscreen(bool on)  { enableFullscreenKeys(on); }   // old name

inline bool isWindowFocused()   { return window_detail::focused(); }
inline bool isWindowMinimized() { return window_detail::hwnd && IsIconic(window_detail::hwnd); }

// ------------------------------------------------------------------ pixels

inline uint32_t* screenBuffer() { return window_detail::buffer; }   // buffer[y * screenWidth() + x]
inline int screenWidth()        { return window_detail::width; }
inline int screenHeight()       { return window_detail::height; }

// Set one pixel. Off-screen coordinates are ignored.
inline void putPixel(int x, int y, uint32_t color) {
  using namespace window_detail;
  if (buffer && unsigned(x) < unsigned(width) && unsigned(y) < unsigned(height))
    buffer[size_t(y) * width + x] = color & 0xFFFFFF;
}

// Read one pixel (0 = black if off-screen).
inline uint32_t getPixel(int x, int y) {
  using namespace window_detail;
  if (buffer && unsigned(x) < unsigned(width) && unsigned(y) < unsigned(height))
    return buffer[size_t(y) * width + x];
  return 0;
}

// Mix a see-through color (rgba) over what's already there.
inline void blendPixel(int x, int y, uint32_t argb) {
  using namespace window_detail;
  if (buffer && unsigned(x) < unsigned(width) && unsigned(y) < unsigned(height)) {
    uint32_t& d = buffer[size_t(y) * width + x];
    d = blend(d, argb);
  }
}

inline void clearScreen(uint32_t color) {
  using namespace window_detail;
  if (!buffer) return;
  color &= 0xFFFFFF;
  const size_t n = size_t(width) * height;
  for (size_t i = 0; i < n; ++i) buffer[i] = color;
}

// Filled rectangle, clipped to the screen.
inline void fillRect(int x, int y, int w, int h, uint32_t color) {
  using namespace window_detail;
  if (!buffer) return;
  int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int x1 = x + w > width ? width : x + w;
  int y1 = y + h > height ? height : y + h;
  color &= 0xFFFFFF;
  for (int py = y0; py < y1; ++py) {
    uint32_t* row = buffer + size_t(py) * width;
    for (int px = x0; px < x1; ++px) row[px] = color;
  }
}

// ------------------------------------------------------------------ keyboard

// Key held right now (as of the last drawScreen). Mouse buttons work too
// (VK_LBUTTON, VK_RBUTTON, VK_MBUTTON).
inline bool isKeyDown(int vk) {
  using namespace window_detail;
  switch (vk) {
  case VK_LBUTTON:  return down[MOUSE_LEFT];
  case VK_RBUTTON:  return down[MOUSE_RIGHT];
  case VK_MBUTTON:  return down[MOUSE_MIDDLE];
  case VK_XBUTTON1: return down[MOUSE_X1];
  case VK_XBUTTON2: return down[MOUSE_X2];
  }
  return vk > 0 && vk < 256 && keyDown[vk];
}

// Key went down / up this frame (true for exactly one frame).
inline bool isKeyPressed(int vk)  { return vk > 0 && vk < 256 && window_detail::keyPressed[vk]; }
inline bool isKeyReleased(int vk) { return vk > 0 && vk < 256 && window_detail::keyReleased[vk]; }

// Characters typed this frame, UTF-8 (respects keyboard layout, Shift, Arabic
// keyboard etc.). For text boxes: append this, and use isKeyPressed(VK_BACK)
// for backspace and VK_RETURN for enter.
inline const std::string& getTypedText() { return window_detail::typedText; }

// ------------------------------------------------------------------ mouse

// Cursor position in buffer pixels (handles scale, resizing, fullscreen and
// black bars). Can be outside the buffer when the cursor is outside the image.
inline void getMousePosition(int& x, int& y) {
  using namespace window_detail;
  x = y = 0;
  if (!hwnd) return;
  POINT p;
  GetCursorPos(&p);
  ScreenToClient(hwnd, &p);
  RECT v = viewport();
  int vw = v.right - v.left > 0 ? v.right - v.left : 1;
  int vh = v.bottom - v.top > 0 ? v.bottom - v.top : 1;
  long long px = p.x - v.left, py = p.y - v.top;
  x = int(px * width / vw - (px < 0 ? 1 : 0));   // floor, also for negatives
  y = int(py * height / vh - (py < 0 ? 1 : 0));
}

// Move the cursor to a buffer pixel.
inline void setMousePosition(int x, int y) {
  using namespace window_detail;
  if (!hwnd || width <= 0 || height <= 0) return;
  RECT v = viewport();
  POINT p = {LONG(v.left + (x + 0.5) * (v.right - v.left) / width),
             LONG(v.top  + (y + 0.5) * (v.bottom - v.top) / height)};
  ClientToScreen(hwnd, &p);
  SetCursorPos(p.x, p.y);
}

inline bool isMouseInWindow() {
  using namespace window_detail;
  if (!hwnd) return false;
  POINT p;
  GetCursorPos(&p);
  if (WindowFromPoint(p) != hwnd) return false;
  int x, y;
  getMousePosition(x, y);
  return unsigned(x) < unsigned(width) && unsigned(y) < unsigned(height);
}

// Raw mouse movement this frame, in mouse counts. Keeps working while the
// cursor is locked: use it for camera rotation (no deltaTime needed).
inline void getMouseDelta(int& dx, int& dy) {
  dx = window_detail::deltaX;
  dy = window_detail::deltaY;
}

// Wheel notches this frame (+1 = one notch away from you).
inline float getMouseWheel() { return window_detail::wheel; }

inline bool isMouseDown(MouseButton b)     { return window_detail::down[b]; }
inline bool isMousePressed(MouseButton b)  { return window_detail::pressed[b]; }
inline bool isMouseReleased(MouseButton b) { return window_detail::released[b]; }

inline void hideCursor() {
  window_detail::cursorHidden = true;
  window_detail::refreshCursor();
}
inline void showCursor() {
  window_detail::cursorHidden = false;
  window_detail::refreshCursor();
}
inline bool isCursorHidden() { return window_detail::cursorHidden; }

// FPS-style mouse look: cursor hidden, kept in the window. Released while
// alt-tabbed away and applied again when you come back.
inline void lockCursor(bool lock = true) {
  window_detail::cursorLocked = lock;
  if (window_detail::hwnd) window_detail::applyLock();
  window_detail::refreshCursor();
}
inline void unlockCursor()   { lockCursor(false); }
inline bool isCursorLocked() { return window_detail::cursorLocked; }

// ------------------------------------------------------------------ time

// Seconds since openWindow() (high precision).
inline double getTime() { return window_detail::now(); }

// Seconds the last frame took. Multiply movement by it so speed doesn't depend
// on FPS. Can be large after a pause (dragging the window, a breakpoint), so
// cap it for physics: float dt = std::min(getDeltaTime(), 0.05f);
inline float getDeltaTime() { return float(window_detail::deltaTime); }

// Smoothed frames per second (for showing on screen).
inline float getFPS() { return float(window_detail::fps); }

// Limit the frame rate (drawScreen waits). 0 = unlimited.
inline void setTargetFPS(int fps) {
  using namespace window_detail;
  if (fps > 0) {
    frameTarget = 1.0 / fps;
    beginFineTimer();
  } else {
    frameTarget = 0;
    endFineTimer();
  }
}

// ------------------------------------------------------------------ pictures

// Load a PNG, JPG, BMP or GIF (first frame) with transparency.
// Returns a Picture with loaded() == false if it can't be read.
inline Picture loadPicture(const char* path) {
  using namespace window_detail;
  Picture pic;
  IWICImagingFactory* f = wicFactory();
  if (!f || !path) return pic;

  IWICBitmapDecoder*     decoder   = nullptr;
  IWICBitmapFrameDecode* frame     = nullptr;
  IWICFormatConverter*   converter = nullptr;
  if (SUCCEEDED(f->CreateDecoderFromFilename(toWide(path).c_str(), nullptr, GENERIC_READ,
                                             WICDecodeMetadataCacheOnDemand, &decoder)) &&
      SUCCEEDED(decoder->GetFrame(0, &frame)) &&
      SUCCEEDED(f->CreateFormatConverter(&converter)) &&
      SUCCEEDED(converter->Initialize(frame, wicFormatBGRA, WICBitmapDitherTypeNone,
                                      nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    if (w > 0 && h > 0) {
      pic.pixels.resize(size_t(w) * h);
      if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, UINT(pic.pixels.size() * 4),
                                          reinterpret_cast<BYTE*>(pic.pixels.data())))) {
        pic.width  = int(w);
        pic.height = int(h);
      } else {
        pic.pixels.clear();
      }
    }
  }
  if (converter) converter->Release();
  if (frame)     frame->Release();
  if (decoder)   decoder->Release();
  return pic;
}
inline Picture loadPicture(const std::string& path) { return loadPicture(path.c_str()); }

// Draw part of a picture (sx, sy, sw, sh) into a screen rectangle (x, y, w, h),
// scaled with sharp pixels and blended by alpha. Use it for sprite sheets.
inline void drawPictureRegion(const Picture& pic, int sx, int sy, int sw, int sh,
                              int x, int y, int w, int h) {
  using namespace window_detail;
  if (!pic.loaded() || !buffer || sw <= 0 || sh <= 0 || w <= 0 || h <= 0) return;
  int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int x1 = x + w > width ? width : x + w;
  int y1 = y + h > height ? height : y + h;
  for (int py = y0; py < y1; ++py) {
    int iy = sy + int((long long)(py - y) * sh / h);
    if (unsigned(iy) >= unsigned(pic.height)) continue;
    const uint32_t* src = &pic.pixels[size_t(iy) * pic.width];
    uint32_t* dst = buffer + size_t(py) * width;
    for (int px = x0; px < x1; ++px) {
      int ix = sx + int((long long)(px - x) * sw / w);
      if (unsigned(ix) >= unsigned(pic.width)) continue;
      dst[px] = blend(dst[px], src[ix]);
    }
  }
}

// Whole picture at (x, y), original size or stretched to w x h.
inline void drawPicture(const Picture& pic, int x, int y, int w = -1, int h = -1) {
  drawPictureRegion(pic, 0, 0, pic.width, pic.height, x, y,
                    w < 0 ? pic.width : w, h < 0 ? pic.height : h);
}

// Load (first time only) and draw a picture file. Fine to call every frame.
// Returns false if the file can't be loaded.
inline bool drawPicture(const char* path, int x, int y, int w = -1, int h = -1) {
  using namespace window_detail;
  auto it = pictureCache.find(path);
  if (it == pictureCache.end()) it = pictureCache.emplace(path, loadPicture(path)).first;
  if (!it->second.loaded()) return false;
  drawPicture(it->second, x, y, w, h);
  return true;
}
inline bool drawPicture(const std::string& path, int x, int y, int w = -1, int h = -1) {
  return drawPicture(path.c_str(), x, y, w, h);
}

// Forget cached picture files (e.g. to reload one you edited).
inline void clearPictureCache() { window_detail::pictureCache.clear(); }
