#include "compat_internal.h"

#include <emscripten.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <unistd.h>

namespace {

constexpr int kInitialBackoffMs = 500;
constexpr int kMaxBackoffMs = 30000;

std::atomic<int> g_networkConnected{1};
std::atomic<int> g_reconnectAttempts{0};
std::atomic<int> g_lastBackoffMs{0};

int ComputeBackoffMs(int attempt) {
  if (attempt <= 0) return 0;
  int shift = std::min(attempt - 1, 6);
  int delay = kInitialBackoffMs << shift;
  return std::min(delay, kMaxBackoffMs);
}

EM_JS(void, WydNotifyJsNetworkState, (int connected, int attempt, int backoff_ms), {
  try {
    if (typeof window === 'undefined') return;
    const detail = {
      connected: !!connected,
      attempt: attempt | 0,
      backoffMs: backoff_ms | 0
    };
    window.dispatchEvent(new CustomEvent('openwyd:network-status', { detail }));
  } catch (_) {}
});

}  // namespace

extern "C" {

int WSAStartup(WORD wVersionRequested, WSAData* lpWSAData) {
  if (lpWSAData) {
    std::memset(lpWSAData, 0, sizeof(*lpWSAData));
    lpWSAData->wVersion = wVersionRequested;
    lpWSAData->wHighVersion = wVersionRequested;
  }
  return 0;
}

int WSACleanup(void) { return 0; }
int WSAGetLastError(void) { return errno; }
extern "C" int wyd_wasm_socket_async_select(SOCKET, HWND, unsigned int, long);

int WSAAsyncSelect(SOCKET socket, HWND window, unsigned int message, long events) {
  return wyd_wasm_socket_async_select(socket, window, message, events);
}

int closesocket(SOCKET s) {
  return close(static_cast<int>(s));
}

int wyd_network_notify_disconnect() {
  g_networkConnected.store(0);
  const int attempt = g_reconnectAttempts.fetch_add(1) + 1;
  const int backoff = ComputeBackoffMs(attempt);
  g_lastBackoffMs.store(backoff);
  WydNotifyJsNetworkState(0, attempt, backoff);
  return backoff;
}

int wyd_network_notify_connected() {
  g_networkConnected.store(1);
  g_reconnectAttempts.store(0);
  g_lastBackoffMs.store(0);
  WydNotifyJsNetworkState(1, 0, 0);
  return 1;
}

int wyd_network_backoff_ms() {
  return g_lastBackoffMs.load();
}

int wyd_network_reconnect_attempts() {
  return g_reconnectAttempts.load();
}

int wyd_network_is_connected() {
  return g_networkConnected.load();
}

}  // extern "C"
