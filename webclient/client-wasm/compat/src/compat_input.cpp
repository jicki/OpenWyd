#include "compat_internal.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <utility>

namespace {

using wyd_compat::ComRefBase;

constexpr unsigned int kWydMouseMove = 0x0200u;
constexpr unsigned int kWydLButtonDown = 0x0201u;
constexpr unsigned int kWydLButtonUp = 0x0202u;
constexpr unsigned int kWydRButtonDown = 0x0204u;
constexpr unsigned int kWydRButtonUp = 0x0205u;
constexpr unsigned int kWydMButtonDown = 0x0207u;
constexpr unsigned int kWydMButtonUp = 0x0208u;
constexpr unsigned int kWydMouseWheel = 0x020Au;
constexpr unsigned int kWydMkLButton = 0x0001u;
constexpr unsigned int kWydMkRButton = 0x0002u;
constexpr unsigned int kWydMkMButton = 0x0010u;

struct WydDInputMouseState {
  std::mutex mutex;
  bool has_position = false;
  LONG x = 0;
  LONG y = 0;
  LONG dx = 0;
  LONG dy = 0;
  LONG wheel = 0;
  BYTE buttons[8] = {};
  unsigned int event_count = 0;
  unsigned int last_msg = 0;
  unsigned int last_wparam = 0;
};

WydDInputMouseState g_wydDInputMouse;

struct WydInputKeyState {
  std::mutex mutex;
  std::array<unsigned char, 256> down{};
  unsigned int event_count = 0;
  unsigned int last_msg = 0;
  unsigned int last_key = 0;
};

WydInputKeyState g_wydInputKeys;



void WydSetMouseButtonLocked(int index, bool down) {
  if (index < 0 || index >= 8) return;
  g_wydDInputMouse.buttons[index] = down ? 0x80 : 0x00;
}

void WydSyncMouseButtonsFromWParamLocked(unsigned int wParam) {
  WydSetMouseButtonLocked(0, (wParam & kWydMkLButton) != 0);
  WydSetMouseButtonLocked(1, (wParam & kWydMkRButton) != 0);
  WydSetMouseButtonLocked(2, (wParam & kWydMkMButton) != 0);
}

}  // namespace

namespace wyd_compat {

void WydInputKeyEvent(unsigned int msg, unsigned int key) {
  std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
  if (key < g_wydInputKeys.down.size()) {
    if (msg == 0x0100u || msg == 0x0104u) {
      g_wydInputKeys.down[key] = 1;
    } else if (msg == 0x0101u || msg == 0x0105u) {
      g_wydInputKeys.down[key] = 0;
    }
  }
  g_wydInputKeys.last_msg = msg;
  g_wydInputKeys.last_key = key;
  ++g_wydInputKeys.event_count;
}

short WydInputKeyQuery(int key) {
  if (key < 0 || key >= static_cast<int>(g_wydInputKeys.down.size())) return 0;
  std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
  return g_wydInputKeys.down[static_cast<size_t>(key)] ? static_cast<short>(0x8000) : 0;
}


void WydDInputMouseEvent(unsigned int msg, unsigned int wParam, int x, int y, int wheel_delta) {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  const LONG next_x = static_cast<LONG>(x);
  const LONG next_y = static_cast<LONG>(y);
  if (g_wydDInputMouse.has_position) {
    g_wydDInputMouse.dx += next_x - g_wydDInputMouse.x;
    g_wydDInputMouse.dy += next_y - g_wydDInputMouse.y;
  } else {
    g_wydDInputMouse.has_position = true;
  }
  g_wydDInputMouse.x = next_x;
  g_wydDInputMouse.y = next_y;
  g_wydDInputMouse.wheel += static_cast<LONG>(wheel_delta);
  g_wydDInputMouse.last_msg = msg;
  g_wydDInputMouse.last_wparam = wParam;
  ++g_wydDInputMouse.event_count;

  switch (msg) {
    case kWydLButtonDown:
      WydSetMouseButtonLocked(0, true);
      break;
    case kWydLButtonUp:
      WydSetMouseButtonLocked(0, false);
      break;
    case kWydRButtonDown:
      WydSetMouseButtonLocked(1, true);
      break;
    case kWydRButtonUp:
      WydSetMouseButtonLocked(1, false);
      break;
    case kWydMButtonDown:
      WydSetMouseButtonLocked(2, true);
      break;
    case kWydMButtonUp:
      WydSetMouseButtonLocked(2, false);
      break;
    case kWydMouseMove:
    case kWydMouseWheel:
      WydSyncMouseButtonsFromWParamLocked(wParam);
      break;
    default:
      break;
  }
}

HRESULT WydCopyDInputMouseState(DWORD cbData, LPVOID lpvData) {
  if (!lpvData || cbData == 0) return E_POINTER;

  DIMOUSESTATE2 dims2{};
  {
    std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
    dims2.lX = g_wydDInputMouse.dx;
    dims2.lY = g_wydDInputMouse.dy;
    dims2.lZ = g_wydDInputMouse.wheel;
    std::memcpy(dims2.rgbButtons, g_wydDInputMouse.buttons, sizeof(dims2.rgbButtons));
    g_wydDInputMouse.dx = 0;
    g_wydDInputMouse.dy = 0;
    g_wydDInputMouse.wheel = 0;
  }

  std::memset(lpvData, 0, cbData);
  std::memcpy(lpvData, &dims2, std::min<size_t>(cbData, sizeof(dims2)));
  return S_OK;
}


}  // namespace wyd_compat

namespace {

using wyd_compat::WydCopyDInputMouseState;

class DummyDirectInputDevice8 final : public IDirectInputDevice8A, private ComRefBase {
 public:
  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  HRESULT GetCapabilities(DIDEVCAPS* lpDIDevCaps) override {
    if (lpDIDevCaps) {
      if (lpDIDevCaps->dwSize >= sizeof(DIDEVCAPS)) {
        lpDIDevCaps->dwAxes = 2;
        lpDIDevCaps->dwButtons = 3;
      }
    }
    return S_OK;
  }

  HRESULT Acquire() override { return S_OK; }
  HRESULT Unacquire() override { return S_OK; }

  HRESULT GetDeviceState(DWORD cbData, LPVOID lpvData) override {
    if (cbData == 256 && lpvData) {
      auto* out = static_cast<unsigned char*>(lpvData);
      std::memset(out, 0, 256);
      std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
      // Map Win32 VK state onto DirectInput8 256-byte key state table (DIK scancodes).
      static constexpr std::pair<unsigned char, unsigned char> kVkToDik[] = {
          {0x1B, 0x01}, {0x31, 0x02}, {0x32, 0x03}, {0x33, 0x04}, {0x34, 0x05},
          {0x35, 0x06}, {0x36, 0x07}, {0x37, 0x08}, {0x38, 0x09}, {0x39, 0x0A},
          {0x30, 0x0B}, {0x08, 0x0E}, {0x09, 0x0F}, {0x51, 0x10}, {0x57, 0x11},
          {0x45, 0x12}, {0x52, 0x13}, {0x54, 0x14}, {0x59, 0x15}, {0x55, 0x16},
          {0x49, 0x17}, {0x4F, 0x18}, {0x50, 0x19}, {0x0D, 0x1C}, {0x11, 0x1D},
          {0x41, 0x1E}, {0x53, 0x1F}, {0x44, 0x20}, {0x46, 0x21}, {0x47, 0x22},
          {0x48, 0x23}, {0x4A, 0x24}, {0x4B, 0x25}, {0x4C, 0x26}, {0x10, 0x2A},
          {0x5A, 0x2C}, {0x58, 0x2D}, {0x43, 0x2E}, {0x56, 0x2F}, {0x42, 0x30},
          {0x4E, 0x31}, {0x4D, 0x32}, {0x12, 0x38}, {0x20, 0x39}, {0x70, 0x3B},
          {0x71, 0x3C}, {0x72, 0x3D}, {0x73, 0x3E}, {0x74, 0x3F}, {0x75, 0x40},
          {0x76, 0x41}, {0x77, 0x42}, {0x78, 0x43}, {0x79, 0x44}, {0x26, 0xC8},
          {0x25, 0xCB}, {0x27, 0xCD}, {0x28, 0xD0},
      };
      for (const auto& [vk, dik] : kVkToDik) {
        if (g_wydInputKeys.down[vk]) out[dik] = 0x80;
      }
      return S_OK;
    }
    return WydCopyDInputMouseState(cbData, lpvData);
  }

  HRESULT SetDataFormat(const DIDATAFORMAT*) override { return S_OK; }
  HRESULT SetCooperativeLevel(HWND, DWORD) override { return S_OK; }
};

class DummyDirectInput8 final : public IDirectInput8A, private ComRefBase {
 public:
  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  HRESULT CreateDevice(REFGUID, IDirectInputDevice8A** lplpDirectInputDevice, IUnknown*) override {
    if (!lplpDirectInputDevice) return E_POINTER;
    *lplpDirectInputDevice = new DummyDirectInputDevice8();
    return S_OK;
  }
};


}  // namespace

namespace {

std::mutex g_wydImeMutex;
unsigned int g_wydImeCommitCount = 0;
std::string g_wydImeLastCommit;

}  // namespace

extern "C" {

int wyd_input_ime_commit(const char* utf8) {
  if (!utf8 || !*utf8) return 0;
  // Preserve multi-byte UTF-8 characters (CJK, accented Portuguese, ASCII)
  // cleanly without splitting codepoints or converting CJK to '?'.
  const std::string safe_utf8 = wyd_compat::Utf8SafeTruncate(utf8, 255);
  if (safe_utf8.empty()) return 0;
  std::lock_guard<std::mutex> lock(g_wydImeMutex);
  g_wydImeLastCommit = safe_utf8;
  ++g_wydImeCommitCount;
  return 1;
}

unsigned int wyd_input_ime_commit_count() {
  std::lock_guard<std::mutex> lock(g_wydImeMutex);
  return g_wydImeCommitCount;
}

const char* wyd_input_ime_last_commit() {
  static std::string snapshot;
  std::lock_guard<std::mutex> lock(g_wydImeMutex);
  snapshot = g_wydImeLastCommit;
  return snapshot.c_str();
}

void wyd_dinput_mouse_event(unsigned int msg, unsigned int wParam, int x, int y, int wheel_delta) {
  wyd_compat::WydDInputMouseEvent(msg, wParam, x, y, wheel_delta);
}

void wyd_dinput_key_event(unsigned int msg, unsigned int key) {
  wyd_compat::WydInputKeyEvent(msg, key);
}

unsigned int wyd_input_key_event_count() {
  std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
  return g_wydInputKeys.event_count;
}

unsigned int wyd_input_key_last_msg() {
  std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
  return g_wydInputKeys.last_msg;
}

unsigned int wyd_input_key_last_key() {
  std::lock_guard<std::mutex> lock(g_wydInputKeys.mutex);
  return g_wydInputKeys.last_key;
}

int wyd_input_mouse_x() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return static_cast<int>(g_wydDInputMouse.x);
}

int wyd_input_mouse_y() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return static_cast<int>(g_wydDInputMouse.y);
}

int wyd_input_mouse_left_down() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return (g_wydDInputMouse.buttons[0] & 0x80) ? 1 : 0;
}

int wyd_input_mouse_right_down() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return (g_wydDInputMouse.buttons[1] & 0x80) ? 1 : 0;
}

int wyd_input_mouse_middle_down() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return (g_wydDInputMouse.buttons[2] & 0x80) ? 1 : 0;
}

unsigned int wyd_input_mouse_event_count() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return g_wydDInputMouse.event_count;
}

unsigned int wyd_input_mouse_last_msg() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return g_wydDInputMouse.last_msg;
}

unsigned int wyd_input_mouse_last_wparam() {
  std::lock_guard<std::mutex> lock(g_wydDInputMouse.mutex);
  return g_wydDInputMouse.last_wparam;
}

short GetAsyncKeyState(int key) { return wyd_compat::WydInputKeyQuery(key); }
short GetKeyState(int key) { return wyd_compat::WydInputKeyQuery(key); }

HRESULT DirectInput8Create(HINSTANCE, DWORD, REFIID, void** ppvOut, IUnknown*) {
  if (!ppvOut) return E_POINTER;
  *ppvOut = new DummyDirectInput8();
  return S_OK;
}


}  // extern "C"
