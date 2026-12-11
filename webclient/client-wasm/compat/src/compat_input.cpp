#include "compat_internal.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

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

extern "C" {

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
