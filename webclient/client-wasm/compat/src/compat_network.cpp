#include "compat_internal.h"

#include <cerrno>
#include <cstring>
#include <unistd.h>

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


}  // extern "C"
