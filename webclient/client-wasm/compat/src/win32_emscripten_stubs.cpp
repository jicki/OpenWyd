#include "compat_internal.h"

#include <emscripten.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <fnmatch.h>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

using wyd_compat::DibSection;
using wyd_compat::HdcState;
using wyd_compat::kDefaultHeight;
using wyd_compat::kDefaultWidth;
using wyd_compat::kFileAttributeDirectory;
using wyd_compat::kFileAttributeNormal;

std::atomic<uintptr_t> g_handle_seed{0x1000};
std::atomic<DWORD> g_last_error{0};
std::chrono::steady_clock::time_point g_start_tick = std::chrono::steady_clock::now();
bool g_fake_time_enabled = false;
DWORD g_fake_time_ms = 0;
bool g_debug_demo_camera_offset_enabled = false;
float g_debug_demo_camera_offset_x = 0.0f;
float g_debug_demo_camera_offset_y = 0.0f;
float g_debug_demo_camera_offset_z = 0.0f;
float g_debug_demo_camera_offset_h = 0.0f;
float g_debug_demo_camera_offset_v = 0.0f;
HCURSOR g_current_cursor = nullptr;

struct FileHandle {
  int fd = -1;
};

struct FindHandle {
  std::vector<std::filesystem::path> entries;
  size_t index = 0;
};

struct InternetHandle {
  std::vector<unsigned char> data;
  size_t cursor = 0;
};



std::unordered_map<void*, DibSection> g_dib_sections;
std::unordered_map<void*, HdcState> g_hdc_states;

std::mutex g_mutex;
std::unordered_set<FileHandle*> g_file_handles;
std::unordered_set<FindHandle*> g_find_handles;
std::unordered_set<InternetHandle*> g_internet_handles;

struct WindowState {
  LONG style = WS_OVERLAPPEDWINDOW;
  LONG user_data = 0;
  HMENU menu = nullptr;
  RECT rect{0, 0, kDefaultWidth, kDefaultHeight};
  std::string text;
  WNDPROC wnd_proc = nullptr;
};

std::unordered_map<HWND, WindowState> g_windows;
std::unordered_map<std::string, WNDPROC> g_window_classes;
std::deque<MSG> g_msg_queue;
HWND g_focus = nullptr;

uint64_t g_shader_file_open_attempts = 0;
uint64_t g_shader_file_open_success = 0;
uint64_t g_shader_file_open_fail = 0;
uint64_t g_shader_file_open_skinmesh = 0;
uint64_t g_shader_file_open_vseffect = 0;
uint64_t g_shader_file_open_pseffect = 0;
uint64_t g_asset_file_open_attempts = 0;
uint64_t g_asset_file_open_success = 0;
uint64_t g_asset_file_open_fail = 0;
uint64_t g_asset_file_open_fail_mesh = 0;
uint64_t g_asset_file_open_fail_env = 0;
uint64_t g_asset_file_open_fail_ui = 0;
uint64_t g_asset_file_open_fail_texture = 0;
uint64_t g_asset_file_open_fail_sound = 0;
std::vector<std::string> g_asset_file_open_fail_samples;
std::unordered_set<std::string> g_asset_file_open_fail_seen;
uint64_t g_asset_path_fallback_attempts = 0;
uint64_t g_asset_path_fallback_hits = 0;
uint64_t g_asset_path_fallback_or010_hits = 0;
std::vector<std::string> g_asset_path_fallback_samples;
std::unordered_set<std::string> g_asset_path_fallback_seen;
std::unordered_map<int, std::string> g_fd_debug_source_paths;
std::string g_last_closed_debug_source_path;

void* NewOpaqueHandle() {
  uintptr_t v = g_handle_seed.fetch_add(0x10);
  return reinterpret_cast<void*>(v);
}

void SetLastErr(DWORD err) {
  g_last_error.store(err, std::memory_order_relaxed);
}

DWORD MillisecondsSinceStart() {
  if (g_fake_time_enabled) return g_fake_time_ms;
  auto now = std::chrono::steady_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - g_start_tick).count();
  if (ms < 0) return 0;
  return static_cast<DWORD>(ms);
}

bool IsNullOrEmpty(const char* s) {
  return !s || *s == '\0';
}

std::string NormalizeWinPath(const char* raw) {
  if (!raw) return {};
  std::string out(raw);
  std::replace(out.begin(), out.end(), '\\', '/');
  while (out.rfind("./", 0) == 0) out.erase(0, 2);
  return out;
}

std::string ToLowerCopy(const std::string& src) {
  std::string out = src;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

constexpr uint32_t kTexCatEnv = 1u << 0;
constexpr uint32_t kTexCatEffect = 1u << 1;
constexpr uint32_t kTexCatUi = 1u << 2;
constexpr uint32_t kTexCatChar = 1u << 3;
constexpr uint32_t kTexCatSky = 1u << 4;
constexpr uint32_t kTexCatWater = 1u << 5;
constexpr uint32_t kTexCatBright = 1u << 6;
constexpr uint32_t kTexCatGround = 1u << 7;
constexpr uint32_t kTexCatShadow = 1u << 8;
constexpr uint32_t kTexCatLightmap = 1u << 9;
constexpr uint32_t kTexCatRain = 1u << 10;
constexpr uint32_t kTexCatPattern = 1u << 11;
constexpr uint32_t kTexCatFont = 1u << 12;
constexpr uint32_t kTexCatModel = 1u << 13;

uint32_t ComputeTextureCategoryFlags(const std::string& path) {
  uint32_t flags = 0;
  const auto has = [&path](const char* needle) {
    return needle && path.find(needle) != std::string::npos;
  };

  if (has("env/") || has("chao") || has("terra") || has("grama") ||
      has("areia") || has("dirt") || has("sand") || has("neve") ||
      has("snow") || has("lava") || has("mount") || has("wood") ||
      has("stone") || has("tree") || has("house") || has("leaf")) {
    flags |= kTexCatEnv;
  }
  if (has("effect/")) flags |= kTexCatEffect;
  if (has("ui/") || has("hud/") || has("panel") || has("interface") ||
      has("button") || has("grid") || has("icon") || has("bar") ||
      has("art/")) {
    flags |= kTexCatUi;
  }
  if (has("char/")) flags |= kTexCatChar;
  if (has("mesh/")) flags |= kTexCatModel;
  if (has("sky")) flags |= kTexCatSky;
  if (has("water")) flags |= kTexCatWater;
  if (has("effect/bright.wys")) flags |= kTexCatBright;
  if (has("shadow")) flags |= kTexCatShadow;
  if (has("lightmap")) flags |= kTexCatLightmap;
  if (has("rain")) flags |= kTexCatRain;
  if (has("pattern")) flags |= kTexCatPattern;
  if (has("chao") || has("terra") || has("grama") || has("areia") ||
      has("dirt") || has("sand") || has("neve") || has("snow") ||
      has("lava") || has("mount") || has("wood") || has("stone")) {
    flags |= kTexCatGround;
  }
  return flags;
}

void TrackShaderFileOpen(const char* raw_path, bool success) {
  if (!raw_path) return;
  const std::string normalized = ToLowerCopy(NormalizeWinPath(raw_path));
  if (normalized.find("/shader/") == std::string::npos || normalized.rfind(".bin") != normalized.size() - 4) return;
  g_shader_file_open_attempts += 1;
  if (success) g_shader_file_open_success += 1;
  else g_shader_file_open_fail += 1;
  if (normalized.find("skinmesh") != std::string::npos) g_shader_file_open_skinmesh += 1;
  if (normalized.find("vseffect") != std::string::npos) g_shader_file_open_vseffect += 1;
  if (normalized.find("pseffect") != std::string::npos) g_shader_file_open_pseffect += 1;
}

void TrackAssetFileOpen(const char* raw_path, bool success) {
  if (!raw_path) return;
  std::string normalized = ToLowerCopy(NormalizeWinPath(raw_path));
  if (normalized.empty()) return;
  const auto has_path_segment = [&](const char* segment) -> bool {
    if (!segment) return false;
    if (normalized.rfind(segment, 0) == 0) return true;
    const std::string with_separator = std::string("/") + segment;
    return normalized.find(with_separator) != std::string::npos;
  };
  g_asset_file_open_attempts += 1;
  if (success) {
    g_asset_file_open_success += 1;
    return;
  }

  g_asset_file_open_fail += 1;
  if (g_asset_file_open_fail_samples.size() < 64u &&
      g_asset_file_open_fail_seen.insert(normalized).second) {
    g_asset_file_open_fail_samples.push_back(normalized);
  }
  if (has_path_segment("mesh/")) g_asset_file_open_fail_mesh += 1;
  if (has_path_segment("env/")) g_asset_file_open_fail_env += 1;
  if (has_path_segment("ui/")) g_asset_file_open_fail_ui += 1;
  if (has_path_segment("sound/")) g_asset_file_open_fail_sound += 1;
  if (normalized.rfind(".bmp") == normalized.size() - 4 ||
      normalized.rfind(".tga") == normalized.size() - 4 ||
      normalized.rfind(".wyt") == normalized.size() - 4 ||
      normalized.rfind(".wys") == normalized.size() - 4 ||
      normalized.rfind(".dds") == normalized.size() - 4) {
    g_asset_file_open_fail_texture += 1;
  }
}

std::filesystem::path ResolveCaseInsensitivePath(const char* raw) {
  auto resolve_single = [](const std::string& input) -> std::filesystem::path {
    std::filesystem::path direct(input);
    std::error_code ec;
    if (std::filesystem::exists(direct, ec) && !ec) return direct;

    std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (ec) cwd = std::filesystem::path(".");

    std::filesystem::path current = direct.is_absolute() ? direct.root_path() : cwd;
    std::filesystem::path rel = direct.is_absolute() ? direct.lexically_relative(direct.root_path()) : direct;

    for (const auto& part : rel) {
      std::string needle = part.string();
      if (needle.empty() || needle == ".") continue;
      if (needle == "..") {
        current = current.parent_path();
        continue;
      }

      std::filesystem::path found;
      for (const auto& entry : std::filesystem::directory_iterator(current, ec)) {
        if (ec) break;
        if (ToLowerCopy(entry.path().filename().string()) == ToLowerCopy(needle)) {
          found = entry.path();
          break;
        }
      }

      if (!found.empty()) {
        current = found;
      } else {
        current /= needle;
      }
    }

    return current;
  };

  auto ends_with = [](const std::string& value, const char* suffix) -> bool {
    if (!suffix) return false;
    const size_t suffix_len = std::strlen(suffix);
    if (value.size() < suffix_len) return false;
    return value.compare(value.size() - suffix_len, suffix_len, suffix) == 0;
  };

  auto build_fallback_candidates = [&](const std::string& normalized) {
    std::vector<std::string> out;
    std::string key = ToLowerCopy(normalized);
    while (!key.empty() && key.front() == '/') key.erase(key.begin());
    if (!ends_with(key, ".msh")) return out;
    if (key.rfind("mesh/or010", 0) != 0 || key.size() < 17u) return out;

    const char family = key[10];
    const char var1 = key[11];
    const char var2 = key[12];
    if (!std::isdigit(static_cast<unsigned char>(var1)) ||
        !std::isdigit(static_cast<unsigned char>(var2))) {
      return out;
    }

    auto push_candidate = [&](char fallback_family) {
      if (fallback_family == family) return;
      std::string candidate = "mesh/or010";
      candidate.push_back(fallback_family);
      candidate.push_back(var1);
      candidate.push_back(var2);
      candidate += ".msh";
      out.push_back(candidate);
    };

    switch (family) {
      case '1': push_candidate('2'); break;
      case '2': push_candidate('1'); break;
      case '3':
      case '5':
        push_candidate('1');
        push_candidate('2');
        break;
      case '4':
      case '6':
        push_candidate('2');
        push_candidate('1');
        break;
      default:
        break;
    }

    return out;
  };

  auto track_fallback = [&](const std::string& requested, const std::string& resolved) {
    if (requested.empty() || resolved.empty() || requested == resolved) return;
    if (requested.rfind("mesh/or010", 0) == 0 && resolved.rfind("mesh/or010", 0) == 0) {
      g_asset_path_fallback_or010_hits += 1;
    }
    if (g_asset_path_fallback_samples.size() < 64u) {
      const std::string sample = requested + " => " + resolved;
      if (g_asset_path_fallback_seen.insert(sample).second) {
        g_asset_path_fallback_samples.push_back(sample);
      }
    }
  };

  std::string normalized = NormalizeWinPath(raw);
  if (normalized.empty()) return {};

  std::filesystem::path resolved = resolve_single(normalized);
  std::error_code ec;
  if (std::filesystem::exists(resolved, ec) && !ec) return resolved;

  const std::string normalized_lower = ToLowerCopy(normalized);
  const std::vector<std::string> fallback_candidates = build_fallback_candidates(normalized);
  if (!fallback_candidates.empty()) {
    g_asset_path_fallback_attempts += static_cast<uint64_t>(fallback_candidates.size());
  }

  for (const auto& candidate : fallback_candidates) {
    std::filesystem::path fallback = resolve_single(candidate);
    ec.clear();
    if (std::filesystem::exists(fallback, ec) && !ec) {
      g_asset_path_fallback_hits += 1;
      track_fallback(normalized_lower, ToLowerCopy(NormalizeWinPath(fallback.string().c_str())));
      return fallback;
    }
  }

  return resolved;
}

std::string ToNarrow(const wchar_t* src) {
  if (!src) return {};
  std::string out;
  while (*src) {
    wchar_t wc = *src++;
    out.push_back((wc >= 0 && wc <= 0x7F) ? static_cast<char>(wc) : '?');
  }
  return out;
}

void FillFindData(const std::filesystem::path& p, WIN32_FIND_DATAA* out) {
  if (!out) return;
  std::memset(out, 0, sizeof(*out));
  auto name = p.filename().string();
  std::strncpy(out->cFileName, name.c_str(), MAX_PATH - 1);
  std::error_code ec;
  auto st = std::filesystem::status(p, ec);
  if (!ec && std::filesystem::is_directory(st)) {
    out->dwFileAttributes = kFileAttributeDirectory;
  } else {
    out->dwFileAttributes = kFileAttributeNormal;
    if (!ec) {
      auto sz = std::filesystem::file_size(p, ec);
      if (!ec) {
        out->nFileSizeLow = static_cast<DWORD>(sz & 0xFFFFFFFFu);
        out->nFileSizeHigh = static_cast<DWORD>((sz >> 32) & 0xFFFFFFFFu);
      }
    }
  }
}

std::vector<std::filesystem::path> EnumeratePattern(const char* pattern) {
  std::vector<std::filesystem::path> out;
  if (IsNullOrEmpty(pattern)) return out;

  std::filesystem::path pat_path(pattern);
  std::filesystem::path dir = pat_path.parent_path();
  std::string file_pattern = pat_path.filename().string();

  if (dir.empty()) dir = std::filesystem::current_path();
  std::error_code ec;
  if (!std::filesystem::exists(dir, ec) || ec) return out;

  bool has_wildcard = file_pattern.find('*') != std::string::npos || file_pattern.find('?') != std::string::npos;
  if (!has_wildcard) {
    std::filesystem::path candidate = dir / file_pattern;
    if (std::filesystem::exists(candidate, ec) && !ec) out.push_back(candidate);
    return out;
  }

  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (ec) break;
    auto name = entry.path().filename().string();
    if (fnmatch(file_pattern.c_str(), name.c_str(), 0) == 0) out.push_back(entry.path());
  }
  return out;
}


}  // namespace

namespace wyd_compat {

void* NewOpaqueHandle() { return ::NewOpaqueHandle(); }
void SetLastErr(DWORD err) { ::SetLastErr(err); }
DWORD MillisecondsSinceStart() { return ::MillisecondsSinceStart(); }
bool IsNullOrEmpty(const char* s) { return ::IsNullOrEmpty(s); }
std::string NormalizeWinPath(const char* raw) { return ::NormalizeWinPath(raw); }
std::string ToLowerCopy(const std::string& src) { return ::ToLowerCopy(src); }
void TrackAssetFileOpen(const char* raw_path, bool success) { ::TrackAssetFileOpen(raw_path, success); }
std::filesystem::path ResolveCaseInsensitivePath(const char* raw_path) { return ::ResolveCaseInsensitivePath(raw_path); }

std::string ConsumeLastClosedDebugSourcePath() {
  std::string out = std::move(g_last_closed_debug_source_path);
  g_last_closed_debug_source_path.clear();
  return out;
}

void ResetAssetFileTelemetry() {
  g_shader_file_open_attempts = 0;
  g_shader_file_open_success = 0;
  g_shader_file_open_fail = 0;
  g_shader_file_open_skinmesh = 0;
  g_shader_file_open_vseffect = 0;
  g_shader_file_open_pseffect = 0;
  g_asset_file_open_attempts = 0;
  g_asset_file_open_success = 0;
  g_asset_file_open_fail = 0;
  g_asset_file_open_fail_mesh = 0;
  g_asset_file_open_fail_env = 0;
  g_asset_file_open_fail_ui = 0;
  g_asset_file_open_fail_texture = 0;
  g_asset_file_open_fail_sound = 0;
  g_asset_file_open_fail_samples.clear();
  g_asset_file_open_fail_seen.clear();
  g_asset_path_fallback_attempts = 0;
  g_asset_path_fallback_hits = 0;
  g_asset_path_fallback_or010_hits = 0;
  g_asset_path_fallback_samples.clear();
  g_asset_path_fallback_seen.clear();
  g_fd_debug_source_paths.clear();
  g_last_closed_debug_source_path.clear();
}

HdcState* HdcStateFor(HDC hdc) {
  auto it = g_hdc_states.find(reinterpret_cast<void*>(hdc));
  return (it == g_hdc_states.end()) ? nullptr : &it->second;
}

DibSection* SelectedDibFor(HDC hdc) {
  HdcState* state = HdcStateFor(hdc);
  if (!state || !state->bitmap) return nullptr;
  auto it = g_dib_sections.find(reinterpret_cast<void*>(state->bitmap));
  return (it == g_dib_sections.end()) ? nullptr : &it->second;
}

}  // namespace wyd_compat

namespace {
using wyd_compat::Clamp01;
using wyd_compat::Cross3;
using wyd_compat::Dot3;
using wyd_compat::HdcStateFor;
using wyd_compat::Normalize3;
using wyd_compat::SelectedDibFor;
}  // namespace

extern "C" {

int MessageBoxA(HWND, LPCSTR lpText, LPCSTR lpCaption, UINT) {
  std::fprintf(stderr, "[MessageBoxA] %s: %s\n", lpCaption ? lpCaption : "msg", lpText ? lpText : "");
  return 1;
}

int MessageBoxW(HWND, LPCWSTR lpText, LPCWSTR lpCaption, UINT) {
  auto text = ToNarrow(lpText);
  auto cap = ToNarrow(lpCaption);
  std::fprintf(stderr, "[MessageBoxW] %s: %s\n", cap.c_str(), text.c_str());
  return 1;
}

DWORD GetTickCount(void) { return MillisecondsSinceStart(); }
DWORD timeGetTime(void) { return MillisecondsSinceStart(); }

void wyd_debug_set_fake_time(DWORD ms) {
  g_fake_time_ms = ms;
  g_fake_time_enabled = true;
}

void wyd_debug_advance_fake_time(DWORD delta_ms) {
  if (!g_fake_time_enabled) {
    g_fake_time_ms = MillisecondsSinceStart();
    g_fake_time_enabled = true;
  }
  g_fake_time_ms += delta_ms;
}

void wyd_debug_clear_fake_time() {
  g_fake_time_enabled = false;
  g_fake_time_ms = 0;
}

DWORD wyd_debug_get_time() {
  return MillisecondsSinceStart();
}

void wyd_debug_set_demo_camera_offset(float dx, float dy, float dz, float dh, float dv) {
  g_debug_demo_camera_offset_x = dx;
  g_debug_demo_camera_offset_y = dy;
  g_debug_demo_camera_offset_z = dz;
  g_debug_demo_camera_offset_h = dh;
  g_debug_demo_camera_offset_v = dv;
  g_debug_demo_camera_offset_enabled = true;
}

void wyd_debug_clear_demo_camera_offset() {
  g_debug_demo_camera_offset_x = 0.0f;
  g_debug_demo_camera_offset_y = 0.0f;
  g_debug_demo_camera_offset_z = 0.0f;
  g_debug_demo_camera_offset_h = 0.0f;
  g_debug_demo_camera_offset_v = 0.0f;
  g_debug_demo_camera_offset_enabled = false;
}

uint32_t wyd_debug_demo_camera_offset_enabled() {
  return g_debug_demo_camera_offset_enabled ? 1u : 0u;
}

float wyd_debug_demo_camera_offset_x() {
  return g_debug_demo_camera_offset_x;
}

float wyd_debug_demo_camera_offset_y() {
  return g_debug_demo_camera_offset_y;
}

float wyd_debug_demo_camera_offset_z() {
  return g_debug_demo_camera_offset_z;
}

float wyd_debug_demo_camera_offset_h() {
  return g_debug_demo_camera_offset_h;
}

float wyd_debug_demo_camera_offset_v() {
  return g_debug_demo_camera_offset_v;
}

DWORD GetLastError(void) { return g_last_error.load(std::memory_order_relaxed); }

void GetLocalTime(SYSTEMTIME* lpSystemTime) {
  if (!lpSystemTime) return;
  std::time_t now = std::time(nullptr);
  std::tm local_tm{};
  localtime_r(&now, &local_tm);
  lpSystemTime->wYear = static_cast<WORD>(local_tm.tm_year + 1900);
  lpSystemTime->wMonth = static_cast<WORD>(local_tm.tm_mon + 1);
  lpSystemTime->wDay = static_cast<WORD>(local_tm.tm_mday);
  lpSystemTime->wDayOfWeek = static_cast<WORD>(local_tm.tm_wday);
  lpSystemTime->wHour = static_cast<WORD>(local_tm.tm_hour);
  lpSystemTime->wMinute = static_cast<WORD>(local_tm.tm_min);
  lpSystemTime->wSecond = static_cast<WORD>(local_tm.tm_sec);
  lpSystemTime->wMilliseconds = 0;
}

void Sleep(DWORD dwMilliseconds) {
  usleep(static_cast<useconds_t>(dwMilliseconds) * 1000u);
}

HANDLE CreateFileA(LPCSTR lpFileName,
                   DWORD dwDesiredAccess,
                   DWORD,
                   LPSECURITY_ATTRIBUTES,
                   DWORD dwCreationDisposition,
                   DWORD,
                   HANDLE) {
  if (IsNullOrEmpty(lpFileName)) {
    SetLastErr(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
  }

  int flags = 0;
  bool can_read = (dwDesiredAccess & GENERIC_READ) != 0;
  bool can_write = (dwDesiredAccess & GENERIC_WRITE) != 0;
  if (can_read && can_write) {
    flags |= O_RDWR;
  } else if (can_write) {
    flags |= O_WRONLY;
  } else {
    flags |= O_RDONLY;
  }

  if (dwCreationDisposition == CREATE_ALWAYS) {
    flags |= O_CREAT | O_TRUNC;
  }

  auto resolved = ResolveCaseInsensitivePath(lpFileName);
  int fd = open(resolved.string().c_str(), flags, 0644);
  if (fd < 0) {
    fd = open(NormalizeWinPath(lpFileName).c_str(), flags, 0644);
  }
  TrackAssetFileOpen(lpFileName, fd >= 0);
  if (fd < 0) {
    SetLastErr(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
  }

  auto* fh = new FileHandle();
  fh->fd = fd;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_file_handles.insert(fh);
  }
  return static_cast<HANDLE>(fh);
}

BOOL ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead, LPDWORD lpNumberOfBytesRead, OVERLAPPED*) {
  if (!hFile || !lpBuffer) return FALSE;
  auto* fh = static_cast<FileHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file_handles.find(fh) == g_file_handles.end()) return FALSE;
  }

  ssize_t n = read(fh->fd, lpBuffer, nNumberOfBytesToRead);
  if (n < 0) {
    if (lpNumberOfBytesRead) *lpNumberOfBytesRead = 0;
    return FALSE;
  }
  if (lpNumberOfBytesRead) *lpNumberOfBytesRead = static_cast<DWORD>(n);
  return TRUE;
}

BOOL WriteFile(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite, LPDWORD lpNumberOfBytesWritten, OVERLAPPED*) {
  if (!hFile || !lpBuffer) return FALSE;
  auto* fh = static_cast<FileHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file_handles.find(fh) == g_file_handles.end()) return FALSE;
  }

  ssize_t n = write(fh->fd, lpBuffer, nNumberOfBytesToWrite);
  if (n < 0) {
    if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = 0;
    return FALSE;
  }
  if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = static_cast<DWORD>(n);
  return TRUE;
}

BOOL CloseHandle(HANDLE hObject) {
  if (!hObject) return TRUE;
  auto* fh = static_cast<FileHandle*>(hObject);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_file_handles.find(fh);
    if (it != g_file_handles.end()) {
      close(fh->fd);
      g_file_handles.erase(it);
      delete fh;
      return TRUE;
    }
  }
  return TRUE;
}

BOOL DeleteFileA(LPCSTR lpFileName) {
  if (IsNullOrEmpty(lpFileName)) return FALSE;
  auto resolved = ResolveCaseInsensitivePath(lpFileName);
  if (unlink(resolved.string().c_str()) == 0) return TRUE;
  auto normalized = NormalizeWinPath(lpFileName);
  return (unlink(normalized.c_str()) == 0) ? TRUE : FALSE;
}

BOOL DeleteFileW(LPCWSTR lpFileName) {
  auto path = ToNarrow(lpFileName);
  return DeleteFileA(path.c_str());
}

BOOL SetFileAttributesA(LPCSTR, DWORD) { return TRUE; }

DWORD GetFileAttributesA(LPCSTR lpFileName) {
  if (IsNullOrEmpty(lpFileName)) return INVALID_FILE_ATTRIBUTES;
  struct stat st {};
  auto resolved = ResolveCaseInsensitivePath(lpFileName);
  if (stat(resolved.string().c_str(), &st) != 0) return INVALID_FILE_ATTRIBUTES;
  if (S_ISDIR(st.st_mode)) return kFileAttributeDirectory;
  return kFileAttributeNormal;
}

BOOL CopyFileA(LPCSTR lpExistingFileName, LPCSTR lpNewFileName, BOOL bFailIfExists) {
  if (IsNullOrEmpty(lpExistingFileName) || IsNullOrEmpty(lpNewFileName)) return FALSE;
  if (bFailIfExists && std::filesystem::exists(lpNewFileName)) return FALSE;

  auto resolved_src = ResolveCaseInsensitivePath(lpExistingFileName);
  auto normalized_dst = NormalizeWinPath(lpNewFileName);

  std::ifstream src(resolved_src, std::ios::binary);
  if (!src) return FALSE;
  std::ofstream dst(normalized_dst, std::ios::binary | std::ios::trunc);
  if (!dst) return FALSE;
  dst << src.rdbuf();
  return dst.good() ? TRUE : FALSE;
}

DWORD SetFilePointer(HANDLE hFile, LONG lDistanceToMove, LPLONG lpDistanceToMoveHigh, DWORD dwMoveMethod) {
  if (!hFile) return 0xFFFFFFFFu;
  auto* fh = static_cast<FileHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file_handles.find(fh) == g_file_handles.end()) return 0xFFFFFFFFu;
  }

  off_t offset = static_cast<off_t>(lDistanceToMove);
  if (lpDistanceToMoveHigh) {
    offset |= (static_cast<off_t>(*lpDistanceToMoveHigh) << 32);
  }

  int whence = SEEK_SET;
  if (dwMoveMethod == FILE_CURRENT) whence = SEEK_CUR;
  else if (dwMoveMethod == FILE_END) whence = SEEK_END;

  off_t pos = lseek(fh->fd, offset, whence);
  if (pos < 0) return 0xFFFFFFFFu;
  return static_cast<DWORD>(pos & 0xFFFFFFFFu);
}

BOOL SetFilePointerEx(HANDLE hFile, LARGE_INTEGER liDistanceToMove, LARGE_INTEGER* lpNewFilePointer, DWORD dwMoveMethod) {
  if (!hFile) return FALSE;
  auto* fh = static_cast<FileHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file_handles.find(fh) == g_file_handles.end()) return FALSE;
  }

  int whence = SEEK_SET;
  if (dwMoveMethod == FILE_CURRENT) whence = SEEK_CUR;
  else if (dwMoveMethod == FILE_END) whence = SEEK_END;

  off_t pos = lseek(fh->fd, static_cast<off_t>(liDistanceToMove.QuadPart), whence);
  if (pos < 0) return FALSE;
  if (lpNewFilePointer) lpNewFilePointer->QuadPart = pos;
  return TRUE;
}

BOOL GetFileSizeEx(HANDLE hFile, LARGE_INTEGER* lpFileSize) {
  if (!hFile || !lpFileSize) return FALSE;
  auto* fh = static_cast<FileHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file_handles.find(fh) == g_file_handles.end()) return FALSE;
  }

  struct stat st {};
  if (fstat(fh->fd, &st) != 0) return FALSE;
  lpFileSize->QuadPart = static_cast<long long>(st.st_size);
  return TRUE;
}

DWORD GetFileSize(HANDLE hFile, LPDWORD lpFileSizeHigh) {
  LARGE_INTEGER li{};
  if (!GetFileSizeEx(hFile, &li)) return 0xFFFFFFFFu;
  if (lpFileSizeHigh) *lpFileSizeHigh = static_cast<DWORD>((li.QuadPart >> 32) & 0xFFFFFFFFu);
  return static_cast<DWORD>(li.QuadPart & 0xFFFFFFFFu);
}

BOOL SetCurrentDirectoryA(LPCSTR lpPathName) {
  if (IsNullOrEmpty(lpPathName)) return FALSE;
  return (chdir(lpPathName) == 0) ? TRUE : FALSE;
}

BOOL SetCurrentDirectoryW(LPCWSTR lpPathName) {
  auto path = ToNarrow(lpPathName);
  return SetCurrentDirectoryA(path.c_str());
}

DWORD GetCurrentDirectoryA(DWORD nBufferLength, LPSTR lpBuffer) {
  if (!lpBuffer || nBufferLength == 0) return 0;
  char* cwd = getcwd(lpBuffer, nBufferLength);
  if (!cwd) return 0;
  return static_cast<DWORD>(std::strlen(lpBuffer));
}

DWORD GetCurrentDirectoryW(DWORD nBufferLength, LPWSTR lpBuffer) {
  if (!lpBuffer || nBufferLength == 0) return 0;
  char tmp[4096]{};
  if (!getcwd(tmp, sizeof(tmp))) return 0;
  size_t len = std::strlen(tmp);
  if (len + 1 > static_cast<size_t>(nBufferLength)) return 0;
  for (size_t i = 0; i < len; ++i) lpBuffer[i] = static_cast<wchar_t>(tmp[i]);
  lpBuffer[len] = 0;
  return static_cast<DWORD>(len);
}

HANDLE FindFirstFileA(LPCSTR lpFileName, WIN32_FIND_DATAA* lpFindFileData) {
  auto entries = EnumeratePattern(lpFileName);
  if (entries.empty()) return INVALID_HANDLE_VALUE;

  auto* fh = new FindHandle();
  fh->entries = std::move(entries);
  fh->index = 0;
  FillFindData(fh->entries[0], lpFindFileData);

  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_find_handles.insert(fh);
  }
  return static_cast<HANDLE>(fh);
}

BOOL FindNextFileA(HANDLE hFindFile, WIN32_FIND_DATAA* lpFindFileData) {
  if (!hFindFile) return FALSE;
  auto* fh = static_cast<FindHandle*>(hFindFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_find_handles.find(fh) == g_find_handles.end()) return FALSE;
  }

  ++fh->index;
  if (fh->index >= fh->entries.size()) return FALSE;
  FillFindData(fh->entries[fh->index], lpFindFileData);
  return TRUE;
}

BOOL FindClose(HANDLE hFindFile) {
  if (!hFindFile) return TRUE;
  auto* fh = static_cast<FindHandle*>(hFindFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_find_handles.find(fh);
    if (it != g_find_handles.end()) {
      g_find_handles.erase(it);
      delete fh;
      return TRUE;
    }
  }
  return TRUE;
}

DWORD GetModuleFileNameA(HMODULE, LPSTR lpFilename, DWORD nSize) {
  const char* fake = "WYD.exe";
  if (!lpFilename || nSize == 0) return 0;
  std::strncpy(lpFilename, fake, nSize - 1);
  lpFilename[nSize - 1] = '\0';
  return static_cast<DWORD>(std::strlen(lpFilename));
}

DWORD GetFullPathNameA(LPCSTR lpFileName, DWORD nBufferLength, LPSTR lpBuffer, LPSTR* lpFilePart) {
  if (IsNullOrEmpty(lpFileName) || !lpBuffer || nBufferLength == 0) return 0;
  std::filesystem::path abs = std::filesystem::absolute(lpFileName);
  auto str = abs.string();
  if (str.size() + 1 > nBufferLength) return static_cast<DWORD>(str.size() + 1);
  std::strncpy(lpBuffer, str.c_str(), nBufferLength - 1);
  lpBuffer[nBufferLength - 1] = '\0';
  if (lpFilePart) {
    auto pos = str.find_last_of('/');
    *lpFilePart = (pos == std::string::npos) ? lpBuffer : (lpBuffer + pos + 1);
  }
  return static_cast<DWORD>(std::strlen(lpBuffer));
}

HMODULE GetModuleHandleA(LPCSTR) { return reinterpret_cast<HMODULE>(1); }
HMODULE LoadLibraryA(LPCSTR) { return reinterpret_cast<HMODULE>(1); }
BOOL FreeLibrary(HMODULE) { return TRUE; }
FARPROC GetProcAddress(HMODULE, LPCSTR) { return nullptr; }

HRSRC FindResourceA(HMODULE, LPCSTR, LPCSTR) { return nullptr; }
HGLOBAL LoadResource(HMODULE, HRSRC) { return nullptr; }
DWORD SizeofResource(HMODULE, HRSRC) { return 0; }
LPVOID LockResource(HGLOBAL) { return nullptr; }

BOOL QueryPerformanceCounter(LARGE_INTEGER* lpPerformanceCount) {
  if (!lpPerformanceCount) return FALSE;
  auto now = std::chrono::steady_clock::now().time_since_epoch();
  auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
  lpPerformanceCount->QuadPart = ns;
  return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER* lpFrequency) {
  if (!lpFrequency) return FALSE;
  lpFrequency->QuadPart = 1000000000LL;
  return TRUE;
}

BOOL GetMessageA(MSG* lpMsg, HWND, UINT, UINT) {
  if (!lpMsg) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_msg_queue.empty()) return FALSE;
  *lpMsg = g_msg_queue.front();
  g_msg_queue.pop_front();
  return (lpMsg->message == WM_QUIT) ? FALSE : TRUE;
}

BOOL PeekMessageA(MSG* lpMsg, HWND, UINT, UINT, UINT wRemoveMsg) {
  if (!lpMsg) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_msg_queue.empty()) return FALSE;
  *lpMsg = g_msg_queue.front();
  if (wRemoveMsg & PM_REMOVE) g_msg_queue.pop_front();
  return TRUE;
}

BOOL TranslateMessage(const MSG*) { return TRUE; }
LRESULT DispatchMessageA(const MSG* lpMsg) {
  if (!lpMsg) return 0;
  WNDPROC wnd_proc = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_windows.find(lpMsg->hwnd);
    if (it != g_windows.end()) wnd_proc = it->second.wnd_proc;
  }
  if (wnd_proc) return wnd_proc(lpMsg->hwnd, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
  return DefWindowProcA(lpMsg->hwnd, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
}

void PostQuitMessage(int nExitCode) {
  MSG msg{};
  msg.message = WM_QUIT;
  msg.wParam = static_cast<WPARAM>(nExitCode);
  std::lock_guard<std::mutex> lock(g_mutex);
  g_msg_queue.push_back(msg);
}

HDC BeginPaint(HWND, PAINTSTRUCT* lpPaint) {
  if (lpPaint) std::memset(lpPaint, 0, sizeof(*lpPaint));
  HDC hdc = reinterpret_cast<HDC>(NewOpaqueHandle());
  g_hdc_states[reinterpret_cast<void*>(hdc)] = HdcState{};
  return hdc;
}

BOOL EndPaint(HWND, const PAINTSTRUCT*) { return TRUE; }
BOOL FillRect(HDC hdc, const RECT* rect, HBRUSH) {
  DibSection* dib = SelectedDibFor(hdc);
  if (!dib || !dib->pixels) return TRUE;
  const int left = rect ? std::max<LONG>(0, rect->left) : 0;
  const int top = rect ? std::max<LONG>(0, rect->top) : 0;
  const int right = rect ? std::min<LONG>(dib->width, rect->right) : dib->width;
  const int bottom = rect ? std::min<LONG>(dib->height, rect->bottom) : dib->height;
  if (right <= left || bottom <= top) return TRUE;
  for (int y = top; y < bottom; ++y) {
    std::fill_n(
        dib->pixels + static_cast<size_t>(y) * static_cast<size_t>(dib->width) + static_cast<size_t>(left),
        right - left,
        0u);
  }
  // Always clear any existing OffscreenCanvas cached for this DIB (both
  // Optimized and Legacy modes, since Legacy can create a surface for CJK).
  wyd_compat::BrowserClearFontSurface(
      dib->pixels, dib->width, dib->height, left, top, right, bottom);
  return TRUE;
}

BOOL SetRect(RECT* lprc, int xLeft, int yTop, int xRight, int yBottom) {
  if (!lprc) return FALSE;
  lprc->left = xLeft;
  lprc->top = yTop;
  lprc->right = xRight;
  lprc->bottom = yBottom;
  return TRUE;
}

BOOL IntersectRect(RECT* lprcDst, const RECT* lprcSrc1, const RECT* lprcSrc2) {
  if (!lprcDst || !lprcSrc1 || !lprcSrc2) return FALSE;
  lprcDst->left = std::max(lprcSrc1->left, lprcSrc2->left);
  lprcDst->top = std::max(lprcSrc1->top, lprcSrc2->top);
  lprcDst->right = std::min(lprcSrc1->right, lprcSrc2->right);
  lprcDst->bottom = std::min(lprcSrc1->bottom, lprcSrc2->bottom);
  return (lprcDst->left < lprcDst->right && lprcDst->top < lprcDst->bottom) ? TRUE : FALSE;
}

EM_JS(void, WydWebSetCursor, (unsigned int resource_id), {
  const canvas =
      Module.canvas ||
      (typeof document !== 'undefined' ? document.querySelector('#canvas') : null);
  if (!canvas) return;

  const state = Module.wydCursorState || (Module.wydCursorState = {
    currentResource: 0,
    entries: new Map()
  });
  const resourceId = resource_id >>> 0;
  state.currentResource = resourceId;

  if (resourceId === 0) {
    canvas.style.cursor = 'none';
    return;
  }

  const path =
      resourceId === 129 ? '/UI/cursor11.CUR' :
      resourceId === 130 ? '/UI/cursor21.CUR' :
      null;
  if (!path) {
    canvas.style.cursor = 'auto';
    return;
  }

  let entry = state.entries.get(resourceId);
  if (!entry) {
    try {
      const bytes = FS.readFile(path);
      let hotspotX = 0;
      let hotspotY = 0;
      if (
        bytes.length >= 14 &&
        bytes[0] === 0 && bytes[1] === 0 &&
        bytes[2] === 2 && bytes[3] === 0
      ) {
        hotspotX = bytes[10] | (bytes[11] << 8);
        hotspotY = bytes[12] | (bytes[13] << 8);
      }
      entry = {
        hotspotX,
        hotspotY,
        url: URL.createObjectURL(
            new Blob([bytes], {type: 'image/x-icon'}))
      };
      state.entries.set(resourceId, entry);
    } catch (_) {
      canvas.style.cursor = 'auto';
      return;
    }
  }

  canvas.style.cursor =
      `url("${entry.url}") ${entry.hotspotX} ${entry.hotspotY}, auto`;
});

BOOL AdjustWindowRect(RECT*, DWORD, BOOL) { return TRUE; }
HCURSOR SetCursor(HCURSOR hCursor) {
  HCURSOR previous = g_current_cursor;
  g_current_cursor = hCursor;
  WydWebSetCursor(
      static_cast<unsigned int>(
          reinterpret_cast<uintptr_t>(hCursor) & 0xFFFFFFFFu));
  return previous;
}
HGDIOBJ GetStockObject(int) { return reinterpret_cast<HGDIOBJ>(NewOpaqueHandle()); }
BOOL DeleteObject(HGDIOBJ object) {
  void* key = reinterpret_cast<void*>(object);
  auto dib = g_dib_sections.find(key);
  if (dib != g_dib_sections.end()) {
    wyd_compat::BrowserDropFontSurface(dib->second.pixels);
    std::free(dib->second.pixels);
    g_dib_sections.erase(dib);
    for (auto& item : g_hdc_states) {
      if (reinterpret_cast<void*>(item.second.bitmap) == key) item.second.bitmap = nullptr;
    }
  }
  if (wyd_compat::IsKnownFontHandle(object)) {
    wyd_compat::DeleteFontHandle(object);
    for (auto& item : g_hdc_states) {
      if (reinterpret_cast<void*>(item.second.font) == key) item.second.font = nullptr;
    }
  }
  return TRUE;
}
HBITMAP LoadBitmapA(HINSTANCE, LPCSTR) { return reinterpret_cast<HBITMAP>(NewOpaqueHandle()); }
HCURSOR LoadCursorA(HINSTANCE, LPCSTR lpCursorName) {
  const uintptr_t resource = reinterpret_cast<uintptr_t>(lpCursorName);
  if (resource != 0 && resource <= 0xFFFFu)
    return reinterpret_cast<HCURSOR>(resource);
  return reinterpret_cast<HCURSOR>(NewOpaqueHandle());
}
HICON LoadIconA(HINSTANCE, LPCSTR) { return reinterpret_cast<HICON>(NewOpaqueHandle()); }
HACCEL LoadAcceleratorsA(HINSTANCE, LPCSTR) { return reinterpret_cast<HACCEL>(NewOpaqueHandle()); }
int TranslateAcceleratorA(HWND, HACCEL, MSG*) { return 0; }
BOOL DestroyAcceleratorTable(HACCEL) { return TRUE; }

HDC GetDC(HWND) {
  HDC hdc = reinterpret_cast<HDC>(NewOpaqueHandle());
  g_hdc_states[reinterpret_cast<void*>(hdc)] = HdcState{};
  return hdc;
}
int ReleaseDC(HWND, HDC) { return 1; }
BOOL SetDeviceGammaRamp(HDC, LPVOID) { return TRUE; }
HDC CreateDCA(LPCSTR, LPCSTR, LPCSTR, const DEVMODEA*) {
  HDC hdc = reinterpret_cast<HDC>(NewOpaqueHandle());
  g_hdc_states[reinterpret_cast<void*>(hdc)] = HdcState{};
  return hdc;
}
HDC CreateCompatibleDC(HDC) {
  HDC hdc = reinterpret_cast<HDC>(NewOpaqueHandle());
  g_hdc_states[reinterpret_cast<void*>(hdc)] = HdcState{};
  return hdc;
}
BOOL DeleteDC(HDC hdc) {
  g_hdc_states.erase(reinterpret_cast<void*>(hdc));
  return TRUE;
}

int GetDeviceCaps(HDC, int index) {
  switch (index) {
    case HORZRES: return kDefaultWidth;
    case VERTRES: return kDefaultHeight;
    case BITSPIXEL: return 32;
    case VREFRESH: return 60;
    default: return 0;
  }
}

HGDIOBJ SelectObject(HDC hdc, HGDIOBJ h) {
  HdcState* state = HdcStateFor(hdc);
  if (!state) return h;
  void* key = reinterpret_cast<void*>(h);
  // Bitmap (DIB section)
  if (g_dib_sections.find(key) != g_dib_sections.end()) {
    HGDIOBJ old = reinterpret_cast<HGDIOBJ>(state->bitmap);
    state->bitmap = reinterpret_cast<HBITMAP>(h);
    return old ? old : h;
  }
  // Font
  if (wyd_compat::IsKnownFontHandle(h)) {
    HGDIOBJ old = reinterpret_cast<HGDIOBJ>(state->font);
    state->font = reinterpret_cast<HFONT>(h);
    return old ? old : h;
  }
  return h;
}

BOOL StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD) { return TRUE; }

HBITMAP CreateDIBSection(HDC, const BITMAPINFO* pbmi, UINT, void** ppvBits, HANDLE, DWORD) {
  int width = kDefaultWidth;
  int height = kDefaultHeight;
  int bpp = 32;
  if (ppvBits) {
    size_t bytes = 0;
    if (pbmi) {
      width = std::max(1L, static_cast<long>(pbmi->bmiHeader.biWidth));
      height = std::max(1L, std::abs(pbmi->bmiHeader.biHeight));
      bpp = std::max(1, static_cast<int>(pbmi->bmiHeader.biBitCount));
      bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(bpp / 8);
    }
    if (bytes == 0) bytes = static_cast<size_t>(kDefaultWidth * kDefaultHeight * 4);
    *ppvBits = std::calloc(1, bytes);
  }
  HBITMAP bitmap = reinterpret_cast<HBITMAP>(NewOpaqueHandle());
  g_dib_sections[reinterpret_cast<void*>(bitmap)] =
      DibSection{width, height, bpp, ppvBits ? static_cast<uint32_t*>(*ppvBits) : nullptr};
  return bitmap;
}

ATOM RegisterClassA(const WNDCLASSA* wndClass) {
  if (!wndClass || !wndClass->lpszClassName || !wndClass->lpfnWndProc) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_window_classes[wndClass->lpszClassName] = wndClass->lpfnWndProc;
  return 1;
}

ATOM RegisterClassExA(const WNDCLASSEXA* wndClass) {
  if (!wndClass || !wndClass->lpszClassName || !wndClass->lpfnWndProc) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_window_classes[wndClass->lpszClassName] = wndClass->lpfnWndProc;
  return 1;
}

BOOL UnregisterClassA(LPCSTR className, HINSTANCE) {
  if (!className) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_window_classes.erase(className) ? TRUE : FALSE;
}

HWND CreateWindowExA(DWORD,
                     LPCSTR lpClassName,
                     LPCSTR lpWindowName,
                     DWORD dwStyle,
                     int X,
                     int Y,
                     int nWidth,
                     int nHeight,
                     HWND,
                     HMENU,
                     HINSTANCE,
                     LPVOID) {
  HWND hwnd = reinterpret_cast<HWND>(NewOpaqueHandle());
  WindowState st;
  st.style = static_cast<LONG>(dwStyle);
  st.rect.left = X;
  st.rect.top = Y;
  st.rect.right = X + ((nWidth > 0) ? nWidth : kDefaultWidth);
  st.rect.bottom = Y + ((nHeight > 0) ? nHeight : kDefaultHeight);
  if (lpWindowName) st.text = lpWindowName;

  std::lock_guard<std::mutex> lock(g_mutex);
  if (lpClassName) {
    auto class_it = g_window_classes.find(lpClassName);
    if (class_it != g_window_classes.end()) st.wnd_proc = class_it->second;
  }
  g_windows[hwnd] = st;
  if (!g_focus) g_focus = hwnd;
  return hwnd;
}

BOOL DestroyWindow(HWND hWnd) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_windows.erase(hWnd);
  if (g_focus == hWnd) g_focus = nullptr;
  return TRUE;
}

BOOL ShowWindow(HWND, int) { return TRUE; }
BOOL UpdateWindow(HWND) { return TRUE; }

BOOL SetWindowTextA(HWND hWnd, LPCSTR lpString) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  it->second.text = lpString ? lpString : "";
  return TRUE;
}

HWND SetFocus(HWND hWnd) {
  std::lock_guard<std::mutex> lock(g_mutex);
  HWND prev = g_focus;
  g_focus = hWnd;
  return prev;
}

HWND GetFocus(void) {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_focus;
}

LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM) { return 0; }
BOOL CloseWindow(HWND) { return TRUE; }

HWND FindWindowA(LPCSTR, LPCSTR lpWindowName) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (IsNullOrEmpty(lpWindowName)) return nullptr;
  for (const auto& kv : g_windows) {
    if (kv.second.text == lpWindowName) return kv.first;
  }
  return nullptr;
}

LPSTR GetCommandLineA(void) {
  static char s_cmdline[] = "WYD.exe";
  return s_cmdline;
}

BOOL AllocConsole(void) { return TRUE; }

BOOL SetWindowPos(HWND hWnd, HWND, int X, int Y, int cx, int cy, UINT) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  it->second.rect.left = X;
  it->second.rect.top = Y;
  if (cx > 0) it->second.rect.right = X + cx;
  if (cy > 0) it->second.rect.bottom = Y + cy;
  return TRUE;
}

BOOL SetMenu(HWND hWnd, HMENU hMenu) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  it->second.menu = hMenu;
  return TRUE;
}

HMENU GetMenu(HWND hWnd) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return nullptr;
  return it->second.menu;
}

BOOL GetClientRect(HWND hWnd, RECT* lpRect) {
  if (!lpRect) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  RECT r = it->second.rect;
  lpRect->left = 0;
  lpRect->top = 0;
  lpRect->right = std::max(0L, r.right - r.left);
  lpRect->bottom = std::max(0L, r.bottom - r.top);
  return TRUE;
}

BOOL GetWindowRect(HWND hWnd, RECT* lpRect) {
  if (!lpRect) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  *lpRect = it->second.rect;
  return TRUE;
}

BOOL ClientToScreen(HWND hWnd, POINT* lpPoint) {
  if (!lpPoint) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  lpPoint->x += it->second.rect.left;
  lpPoint->y += it->second.rect.top;
  return TRUE;
}

BOOL ScreenToClient(HWND hWnd, POINT* lpPoint) {
  if (!lpPoint) return FALSE;
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return FALSE;
  lpPoint->x -= it->second.rect.left;
  lpPoint->y -= it->second.rect.top;
  return TRUE;
}

BOOL PtInRect(const RECT* lprc, POINT pt) {
  if (!lprc) return FALSE;
  return (pt.x >= lprc->left && pt.x < lprc->right && pt.y >= lprc->top && pt.y < lprc->bottom) ? TRUE : FALSE;
}



int MultiByteToWideChar(UINT,
                        DWORD,
                        LPCSTR lpMultiByteStr,
                        int cbMultiByte,
                        LPWSTR lpWideCharStr,
                        int cchWideChar) {
  if (!lpMultiByteStr) return 0;
  int src_len = cbMultiByte;
  if (src_len < 0) src_len = static_cast<int>(std::strlen(lpMultiByteStr) + 1);
  if (!lpWideCharStr || cchWideChar == 0) return src_len;

  int n = std::min(src_len, cchWideChar);
  for (int i = 0; i < n; ++i) lpWideCharStr[i] = static_cast<unsigned char>(lpMultiByteStr[i]);
  if (n == cchWideChar && cchWideChar > 0) lpWideCharStr[cchWideChar - 1] = 0;
  return n;
}

int WideCharToMultiByte(UINT,
                        DWORD,
                        LPCWSTR lpWideCharStr,
                        int cchWideChar,
                        LPSTR lpMultiByteStr,
                        int cbMultiByte,
                        LPCSTR,
                        LPBOOL) {
  if (!lpWideCharStr) return 0;
  int src_len = cchWideChar;
  if (src_len < 0) {
    src_len = 0;
    while (lpWideCharStr[src_len]) ++src_len;
    ++src_len;
  }
  if (!lpMultiByteStr || cbMultiByte == 0) return src_len;

  int n = std::min(src_len, cbMultiByte);
  for (int i = 0; i < n; ++i) {
    wchar_t wc = lpWideCharStr[i];
    lpMultiByteStr[i] = (wc >= 0 && wc <= 0x7F) ? static_cast<char>(wc) : '?';
  }
  if (n == cbMultiByte && cbMultiByte > 0) lpMultiByteStr[cbMultiByte - 1] = '\0';
  return n;
}

LPSTR lstrcpyA(LPSTR dst, LPCSTR src) {
  if (!dst) return nullptr;
  if (!src) {
    dst[0] = '\0';
    return dst;
  }
  std::strcpy(dst, src);
  return dst;
}

LPSTR lstrcpynA(LPSTR dst, LPCSTR src, int max_len) {
  if (!dst || max_len <= 0) return dst;
  if (!src) {
    dst[0] = '\0';
    return dst;
  }
  std::strncpy(dst, src, static_cast<size_t>(max_len) - 1);
  dst[max_len - 1] = '\0';
  return dst;
}

LPSTR lstrcatA(LPSTR dst, LPCSTR src) {
  if (!dst) return nullptr;
  if (src) std::strcat(dst, src);
  return dst;
}

int lstrlenA(LPCSTR s) { return s ? static_cast<int>(std::strlen(s)) : 0; }
int lstrcmpA(LPCSTR a, LPCSTR b) { return std::strcmp(a ? a : "", b ? b : ""); }

int lstrcmpiA(LPCSTR a, LPCSTR b) {
  std::string sa = a ? a : "";
  std::string sb = b ? b : "";
  std::transform(sa.begin(), sa.end(), sa.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  std::transform(sb.begin(), sb.end(), sb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return std::strcmp(sa.c_str(), sb.c_str());
}

LPSTR CharNextA(LPCSTR lpsz) {
  if (!lpsz || *lpsz == '\0') return const_cast<LPSTR>(lpsz);
  const size_t remain = std::strlen(lpsz);
  const size_t cp_len = wyd_compat::Utf8CodepointLength(
      reinterpret_cast<const unsigned char*>(lpsz), remain);
  return const_cast<LPSTR>(lpsz + (cp_len > 0 ? cp_len : 1u));
}

LPSTR CharPrevA(LPCSTR lpszStart, LPCSTR lpszCurrent) {
  if (!lpszStart || !lpszCurrent || lpszCurrent <= lpszStart) return const_cast<LPSTR>(lpszStart);
  const auto* start = reinterpret_cast<const unsigned char*>(lpszStart);
  const auto* cur = reinterpret_cast<const unsigned char*>(lpszCurrent);
  const auto* p = cur - 1;
  // Walk back at most 3 continuation bytes to see if cur ends a valid UTF-8 codepoint.
  size_t back = 0;
  while (p > start && back < 3 && wyd_compat::IsUtf8Continuation(*p)) {
    --p;
    ++back;
  }
  const size_t span = static_cast<size_t>(cur - p);
  if (span > 1 && wyd_compat::Utf8CodepointLength(p, span) == span) {
    return const_cast<LPSTR>(reinterpret_cast<const char*>(p));
  }
  return const_cast<LPSTR>(lpszCurrent - 1);
}

DWORD GetPrivateProfileStringA(LPCSTR,
                               LPCSTR,
                               LPCSTR lpDefault,
                               LPSTR lpReturnedString,
                               DWORD nSize,
                               LPCSTR) {
  if (!lpReturnedString || nSize == 0) return 0;
  const char* src = lpDefault ? lpDefault : "";
  std::strncpy(lpReturnedString, src, nSize - 1);
  lpReturnedString[nSize - 1] = '\0';
  return static_cast<DWORD>(std::strlen(lpReturnedString));
}

BOOL WritePrivateProfileStringA(LPCSTR, LPCSTR, LPCSTR, LPCSTR) { return TRUE; }

BOOL EnumDisplaySettingsA(LPCSTR, DWORD iModeNum, DEVMODEA* lpDevMode) {
  if (!lpDevMode) return FALSE;
  // Minimal but finite display-mode enumeration:
  // - mode 0: a single current/default mode
  // - mode > 0: no more modes
  if (iModeNum > 0) return FALSE;
  if (lpDevMode->dmSize < sizeof(DEVMODEA)) lpDevMode->dmSize = sizeof(DEVMODEA);
  lpDevMode->dmPelsWidth = kDefaultWidth;
  lpDevMode->dmPelsHeight = kDefaultHeight;
  lpDevMode->dmBitsPerPel = 32;
  lpDevMode->dmDisplayFrequency = 60;
  return TRUE;
}

LONG ChangeDisplaySettingsA(DEVMODEA*, DWORD) { return 0; }

LONG RegOpenKeyExA(HKEY, LPCSTR, DWORD, REGSAM, PHKEY phkResult) {
  if (phkResult) *phkResult = nullptr;
  return ERROR_FILE_NOT_FOUND;
}

LONG RegQueryValueExA(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegSetValueExA(HKEY, LPCSTR, DWORD, DWORD, const BYTE*, DWORD) { return ERROR_SUCCESS; }
LONG RegCloseKey(HKEY) { return ERROR_SUCCESS; }

LRESULT SendMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
  return DefWindowProcA(hWnd, Msg, wParam, lParam);
}

LRESULT SendMessageW(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
  return DefWindowProcA(hWnd, Msg, wParam, lParam);
}

BOOL PostMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
  MSG msg{};
  msg.hwnd = hWnd;
  msg.message = Msg;
  msg.wParam = wParam;
  msg.lParam = lParam;
  msg.time = GetTickCount();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_msg_queue.push_back(msg);
  return TRUE;
}

LONG GetWindowLongA(HWND hWnd, int nIndex) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return 0;
  if (nIndex == GWL_STYLE) return it->second.style;
  if (nIndex == GWL_USERDATA) return it->second.user_data;
  return 0;
}

LONG SetWindowLongA(HWND hWnd, int nIndex, LONG dwNewLong) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) return 0;
  LONG old = 0;
  if (nIndex == GWL_STYLE) {
    old = it->second.style;
    it->second.style = dwNewLong;
  } else if (nIndex == GWL_USERDATA) {
    old = it->second.user_data;
    it->second.user_data = dwNewLong;
  }
  return old;
}

LONG_PTR GetWindowLongPtrA(HWND hWnd, int nIndex) {
  return static_cast<LONG_PTR>(GetWindowLongA(hWnd, nIndex));
}

LONG_PTR SetWindowLongPtrA(HWND hWnd, int nIndex, LONG_PTR dwNewLong) {
  return static_cast<LONG_PTR>(SetWindowLongA(hWnd, nIndex, static_cast<LONG>(dwNewLong)));
}

HGLOBAL GlobalAlloc(UINT, SIZE_T dwBytes) { return std::malloc(dwBytes); }
HGLOBAL GlobalFree(HGLOBAL hMem) {
  std::free(hMem);
  return nullptr;
}

HWND GetDlgItem(HWND, int) { return nullptr; }

int GetWindowTextA(HWND hWnd, LPSTR lpString, int nMaxCount) {
  if (!lpString || nMaxCount <= 0) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_windows.find(hWnd);
  if (it == g_windows.end()) {
    lpString[0] = '\0';
    return 0;
  }
  std::strncpy(lpString, it->second.text.c_str(), static_cast<size_t>(nMaxCount) - 1);
  lpString[nMaxCount - 1] = '\0';
  return static_cast<int>(std::strlen(lpString));
}

int GetWindowTextW(HWND hWnd, LPWSTR lpString, int nMaxCount) {
  if (!lpString || nMaxCount <= 0) return 0;
  char tmp[1024]{};
  int n = GetWindowTextA(hWnd, tmp, sizeof(tmp));
  if (n <= 0) {
    lpString[0] = 0;
    return 0;
  }
  int out = std::min(n, nMaxCount - 1);
  for (int i = 0; i < out; ++i) lpString[i] = static_cast<wchar_t>(tmp[i]);
  lpString[out] = 0;
  return out;
}

HKL GetKeyboardLayout(DWORD) { return reinterpret_cast<HKL>(1); }

BOOL GetKeyboardLayoutNameA(LPSTR pwszKLID) {
  if (!pwszKLID) return FALSE;
  std::strcpy(pwszKLID, "00000409");
  return TRUE;
}

UINT ImmGetDescriptionA(HKL, LPSTR lpszDescription, UINT uBufLen) {
  const char* desc = "IME";
  if (!lpszDescription || uBufLen == 0) return static_cast<UINT>(std::strlen(desc));
  std::strncpy(lpszDescription, desc, uBufLen - 1);
  lpszDescription[uBufLen - 1] = '\0';
  return static_cast<UINT>(std::strlen(lpszDescription));
}

HIMC ImmCreateContext(void) { return reinterpret_cast<HIMC>(NewOpaqueHandle()); }
BOOL ImmDestroyContext(HIMC) { return TRUE; }
HIMC ImmGetContext(HWND) { return reinterpret_cast<HIMC>(1); }
BOOL ImmReleaseContext(HWND, HIMC) { return TRUE; }
HIMC ImmAssociateContext(HWND, HIMC hIMC) { return hIMC; }
HWND ImmGetDefaultIMEWnd(HWND hWnd) { return hWnd; }

BOOL ImmGetConversionStatus(HIMC, LPDWORD lpfdwConversion, LPDWORD lpfdwSentence) {
  if (lpfdwConversion) *lpfdwConversion = 0;
  if (lpfdwSentence) *lpfdwSentence = 0;
  return TRUE;
}

BOOL ImmSetConversionStatus(HIMC, DWORD, DWORD) { return TRUE; }
BOOL ImmSetOpenStatus(HIMC, BOOL) { return TRUE; }
BOOL ImmGetOpenStatus(HIMC) { return FALSE; }

void OutputDebugStringA(LPCSTR lpOutputString) {
  if (lpOutputString) std::fprintf(stderr, "[Debug] %s\n", lpOutputString);
}

HANDLE CreateThread(LPSECURITY_ATTRIBUTES,
                    SIZE_T,
                    LPTHREAD_START_ROUTINE lpStartAddress,
                    LPVOID lpParameter,
                    DWORD,
                    LPDWORD lpThreadId) {
  if (lpThreadId) *lpThreadId = 1;
  if (lpStartAddress) lpStartAddress(lpParameter);
  return reinterpret_cast<HANDLE>(NewOpaqueHandle());
}

BOOL VerifyVersionInfoA(LPOSVERSIONINFOEXA, DWORD, DWORDLONG) { return TRUE; }

void* ShellExecuteA(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, int) {
  return reinterpret_cast<void*>(33);
}

void* ShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, int) {
  return reinterpret_cast<void*>(33);
}

HINTERNET InternetOpenA(LPCSTR, DWORD, LPCSTR, LPCSTR, DWORD) {
  auto* h = new InternetHandle();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_internet_handles.insert(h);
  return static_cast<HINTERNET>(h);
}

HINTERNET InternetOpenUrlA(HINTERNET,
                           LPCSTR lpszUrl,
                           LPCSTR,
                           DWORD,
                           DWORD,
                           DWORD_PTR) {
  if (IsNullOrEmpty(lpszUrl)) return nullptr;

  std::string url(lpszUrl);
  std::string path;
  if (url.rfind("file://", 0) == 0) {
    path = url.substr(7);
  } else if (url.find("://") == std::string::npos) {
    path = url;
  }

  auto* h = new InternetHandle();
  if (!path.empty()) {
    auto resolved = ResolveCaseInsensitivePath(path.c_str());
    std::ifstream in(resolved, std::ios::binary);
    if (!in) {
      auto normalized = NormalizeWinPath(path.c_str());
      in.open(normalized, std::ios::binary);
    }
    if (in) {
      h->data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
  }

  std::lock_guard<std::mutex> lock(g_mutex);
  g_internet_handles.insert(h);
  return static_cast<HINTERNET>(h);
}

BOOL InternetReadFile(HINTERNET hFile, LPVOID lpBuffer, DWORD dwNumberOfBytesToRead, LPDWORD lpdwNumberOfBytesRead) {
  if (lpdwNumberOfBytesRead) *lpdwNumberOfBytesRead = 0;
  if (!hFile || !lpBuffer) return FALSE;
  auto* h = static_cast<InternetHandle*>(hFile);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_internet_handles.find(h) == g_internet_handles.end()) return FALSE;
  }

  size_t remain = (h->cursor < h->data.size()) ? (h->data.size() - h->cursor) : 0;
  size_t take = std::min(static_cast<size_t>(dwNumberOfBytesToRead), remain);
  if (take > 0) {
    std::memcpy(lpBuffer, h->data.data() + h->cursor, take);
    h->cursor += take;
  }
  if (lpdwNumberOfBytesRead) *lpdwNumberOfBytesRead = static_cast<DWORD>(take);
  return TRUE;
}

BOOL InternetCloseHandle(HINTERNET hInternet) {
  if (!hInternet) return TRUE;
  auto* h = static_cast<InternetHandle*>(hInternet);
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_internet_handles.find(h);
  if (it != g_internet_handles.end()) {
    g_internet_handles.erase(it);
    delete h;
  }
  return TRUE;
}

DWORD GetAdaptersInfo(PIP_ADAPTER_INFO pAdapterInfo, void* pOutBufLen) {
  if (!pOutBufLen) return 1;
  auto* len = static_cast<ULONG*>(pOutBufLen);
  ULONG need = sizeof(IP_ADAPTER_INFO);

  if (!pAdapterInfo || *len < need) {
    *len = need;
    return 111;  // ERROR_BUFFER_OVERFLOW
  }

  std::memset(pAdapterInfo, 0, sizeof(IP_ADAPTER_INFO));
  std::strncpy(pAdapterInfo->AdapterName, "emscripten0", sizeof(pAdapterInfo->AdapterName) - 1);
  std::strncpy(pAdapterInfo->Description, "WASM Adapter", sizeof(pAdapterInfo->Description) - 1);
  pAdapterInfo->AddressLength = 6;
  pAdapterInfo->Address[0] = 0x02;
  pAdapterInfo->Address[1] = 0x00;
  pAdapterInfo->Address[2] = 0x00;
  pAdapterInfo->Address[3] = 0x00;
  pAdapterInfo->Address[4] = 0x00;
  pAdapterInfo->Address[5] = 0x01;
  pAdapterInfo->Next = nullptr;
  *len = need;
  return ERROR_SUCCESS;
}

HRESULT CoInitialize(LPVOID) { return S_OK; }
void CoUninitialize(void) {}

HRESULT CoCreateInstance(REFCLSID, IUnknown*, DWORD, REFIID, LPVOID* ppv) {
  if (ppv) *ppv = nullptr;
  return E_NOTIMPL;
}


extern "C" FILE* wyd_fopen_case_insensitive(const char* filename, const char* mode) {
  if (!filename || !mode) return nullptr;

  auto resolved = ResolveCaseInsensitivePath(filename);
  FILE* fp = std::fopen(resolved.string().c_str(), mode);
  if (fp) {
    TrackAssetFileOpen(filename, true);
    return fp;
  }

  auto normalized = NormalizeWinPath(filename);
  fp = std::fopen(normalized.c_str(), mode);
  if (fp) {
    TrackAssetFileOpen(filename, true);
    return fp;
  }

  auto normalized_resolved = ResolveCaseInsensitivePath(normalized.c_str());
  fp = std::fopen(normalized_resolved.string().c_str(), mode);
  TrackAssetFileOpen(filename, fp != nullptr);
  return fp;
}

int _open(const char* path, int oflag, ...) {
  mode_t mode = 0644;
  if (oflag & O_CREAT) {
    va_list ap;
    va_start(ap, oflag);
    mode = static_cast<mode_t>(va_arg(ap, int));
    va_end(ap);
  }

  auto remember_debug_source = [&](int fd) {
    if (fd < 0 || !path) return;
    g_fd_debug_source_paths[fd] = ToLowerCopy(NormalizeWinPath(path));
  };

  auto resolved = ResolveCaseInsensitivePath(path);
  int fd = open(resolved.string().c_str(), oflag, mode);
  if (fd >= 0) {
    TrackAssetFileOpen(path, true);
    TrackShaderFileOpen(path, true);
    remember_debug_source(fd);
    return fd;
  }

  auto normalized = NormalizeWinPath(path);
  fd = open(normalized.c_str(), oflag, mode);
  TrackAssetFileOpen(path, fd >= 0);
  TrackShaderFileOpen(path, fd >= 0);
  remember_debug_source(fd);
  return fd;
}

int _close(int fd) {
  auto it = g_fd_debug_source_paths.find(fd);
  if (it != g_fd_debug_source_paths.end()) {
    g_last_closed_debug_source_path = it->second;
    g_fd_debug_source_paths.erase(it);
  }
  return close(fd);
}
int _read(int fd, void* buffer, unsigned int count) { return static_cast<int>(read(fd, buffer, count)); }
int _write(int fd, const void* buffer, unsigned int count) { return static_cast<int>(write(fd, buffer, count)); }
long _lseek(int fd, long offset, int origin) { return static_cast<long>(lseek(fd, offset, origin)); }

int _filelength(int fd) {
  struct stat st {};
  if (fstat(fd, &st) != 0) return -1;
  return static_cast<int>(st.st_size);
}

int _stat64i32(const char* path, struct _stat64i32* out) {
  if (!path || !out) return -1;
  struct stat st {};
  auto resolved = ResolveCaseInsensitivePath(path);
  if (stat(resolved.string().c_str(), &st) != 0) {
    auto normalized = NormalizeWinPath(path);
    if (stat(normalized.c_str(), &st) != 0) return -1;
  }
  out->size = static_cast<long long>(st.st_size);
  out->mode = static_cast<long>(st.st_mode);
  out->mtime_value = static_cast<long>(st.st_mtime);
  return 0;
}

int _commit(int fd) { return fsync(fd); }

HMMIO mmioOpenA(LPSTR pszFileName, MMIOINFO*, DWORD fdwOpen) {
  const char* mode = (fdwOpen & MMIO_WRITE) ? "wb+" : "rb";
  auto resolved = ResolveCaseInsensitivePath(pszFileName);
  FILE* fp = std::fopen(resolved.string().c_str(), mode);
  if (!fp) {
    auto normalized = NormalizeWinPath(pszFileName);
    fp = std::fopen(normalized.c_str(), mode);
  }
  TrackAssetFileOpen(pszFileName, fp != nullptr);
  return reinterpret_cast<HMMIO>(fp);
}

MMRESULT mmioClose(HMMIO hmmio, UINT) {
  if (!hmmio) return 0;
  std::fclose(reinterpret_cast<FILE*>(hmmio));
  return 0;
}

MMRESULT mmioDescend(
    HMMIO hmmio,
    MMCKINFO* chunk,
    const MMCKINFO* parent,
    UINT flags) {
  if (!hmmio || !chunk) return 1;
  FILE* fp = reinterpret_cast<FILE*>(hmmio);

  auto read_dword = [&](DWORD* value) {
    unsigned char bytes[4]{};
    if (std::fread(bytes, 1, sizeof(bytes), fp) != sizeof(bytes)) return false;
    *value = static_cast<DWORD>(bytes[0]) |
             (static_cast<DWORD>(bytes[1]) << 8) |
             (static_cast<DWORD>(bytes[2]) << 16) |
             (static_cast<DWORD>(bytes[3]) << 24);
    return true;
  };

  constexpr DWORD kRiff = 0x46464952u;
  constexpr DWORD kList = 0x5453494Cu;
  constexpr UINT kFindChunk = 0x0010u;

  if (!parent && (flags & kFindChunk) == 0) {
    DWORD id = 0;
    DWORD size = 0;
    if (!read_dword(&id) || !read_dword(&size)) return 1;
    chunk->ckid = id;
    chunk->cksize = size;
    chunk->dwDataOffset = 8;
    chunk->dwFlags = 0;
    chunk->fccType = 0;
    if (id == kRiff || id == kList) {
      if (!read_dword(&chunk->fccType)) return 1;
    }
    return 0;
  }

  const long parent_end = parent
      ? static_cast<long>(parent->dwDataOffset + parent->cksize)
      : std::numeric_limits<long>::max();
  while (std::ftell(fp) >= 0 && std::ftell(fp) + 8 <= parent_end) {
    const long header_offset = std::ftell(fp);
    DWORD id = 0;
    DWORD size = 0;
    if (!read_dword(&id) || !read_dword(&size)) return 1;
    const long data_offset = std::ftell(fp);

    if ((flags & kFindChunk) == 0 || id == chunk->ckid) {
      chunk->ckid = id;
      chunk->cksize = size;
      chunk->dwDataOffset = static_cast<DWORD>(data_offset);
      chunk->dwFlags = 0;
      chunk->fccType = 0;
      if (id == kRiff || id == kList) {
        if (!read_dword(&chunk->fccType)) return 1;
      }
      return 0;
    }

    const long next_offset =
        data_offset + static_cast<long>(size) + static_cast<long>(size & 1u);
    if (next_offset <= header_offset || next_offset > parent_end ||
        std::fseek(fp, next_offset, SEEK_SET) != 0) {
      return 1;
    }
  }
  return 1;
}

MMRESULT mmioAscend(HMMIO hmmio, MMCKINFO* chunk, UINT) {
  if (!hmmio || !chunk) return 1;
  const long next_offset =
      static_cast<long>(chunk->dwDataOffset + chunk->cksize + (chunk->cksize & 1u));
  return std::fseek(reinterpret_cast<FILE*>(hmmio), next_offset, SEEK_SET) == 0 ? 0 : 1;
}

LONG mmioRead(HMMIO hmmio, HPSTR pch, LONG cch) {
  if (!hmmio || !pch || cch <= 0) return -1;
  size_t n = std::fread(pch, 1, static_cast<size_t>(cch), reinterpret_cast<FILE*>(hmmio));
  return static_cast<LONG>(n);
}

LONG mmioWrite(HMMIO hmmio, const char* pch, LONG cch) {
  if (!hmmio || !pch || cch <= 0) return -1;
  size_t n = std::fwrite(pch, 1, static_cast<size_t>(cch), reinterpret_cast<FILE*>(hmmio));
  return static_cast<LONG>(n);
}

MMRESULT mmioCreateChunk(HMMIO, MMCKINFO*, UINT) { return 0; }
MMRESULT mmioGetInfo(HMMIO, MMIOINFO*, UINT) { return 0; }
MMRESULT mmioSetInfo(HMMIO, MMIOINFO*, UINT) { return 0; }
MMRESULT mmioAdvance(HMMIO, MMIOINFO*, UINT) { return 0; }

LONG mmioSeek(HMMIO hmmio, LONG lOffset, int iOrigin) {
  if (!hmmio) return -1;
  int whence = SEEK_SET;
  if (iOrigin == FILE_CURRENT) whence = SEEK_CUR;
  else if (iOrigin == FILE_END) whence = SEEK_END;
  if (std::fseek(reinterpret_cast<FILE*>(hmmio), lOffset, whence) != 0) return -1;
  long pos = std::ftell(reinterpret_cast<FILE*>(hmmio));
  return static_cast<LONG>(pos);
}

D3DXMATRIX* D3DXMatrixIdentity(D3DXMATRIX* out) {
  if (!out) return nullptr;
  std::memset(out, 0, sizeof(*out));
  out->_11 = out->_22 = out->_33 = out->_44 = 1.0f;
  return out;
}

D3DXMATRIX* D3DXMatrixMultiply(D3DXMATRIX* out, const D3DXMATRIX* a, const D3DXMATRIX* b) {
  if (!out || !a || !b) return nullptr;
  D3DXMATRIX r;
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) {
      r.m[i][j] = 0.0f;
      for (int k = 0; k < 4; ++k) {
        r.m[i][j] += a->m[i][k] * b->m[k][j];
      }
    }
  }
  *out = r;
  return out;
}

D3DXMATRIX* D3DXMatrixMultiplyTranspose(D3DXMATRIX* out, const D3DXMATRIX* a, const D3DXMATRIX* b) {
  if (!out || !a || !b) return nullptr;
  D3DXMATRIX tmp;
  D3DXMatrixMultiply(&tmp, a, b);
  return D3DXMatrixTranspose(out, &tmp);
}

D3DXMATRIX* D3DXMatrixTranslation(D3DXMATRIX* out, float x, float y, float z) {
  if (!out) return nullptr;
  D3DXMatrixIdentity(out);
  out->_41 = x;
  out->_42 = y;
  out->_43 = z;
  return out;
}

D3DXMATRIX* D3DXMatrixScaling(D3DXMATRIX* out, float sx, float sy, float sz) {
  if (!out) return nullptr;
  D3DXMatrixIdentity(out);
  out->_11 = sx;
  out->_22 = sy;
  out->_33 = sz;
  return out;
}

D3DXMATRIX* D3DXMatrixTranspose(D3DXMATRIX* out, const D3DXMATRIX* in) {
  if (!out || !in) return nullptr;
  D3DXMATRIX r;
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) {
      r.m[i][j] = in->m[j][i];
    }
  }
  *out = r;
  return out;
}

D3DXMATRIX* D3DXMatrixInverse(D3DXMATRIX* out, float* det, const D3DXMATRIX* in) {
  if (!out || !in) return nullptr;

  float a[4][8]{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) a[r][c] = in->m[r][c];
    a[r][4 + r] = 1.0f;
  }

  float determinant = 1.0f;
  int sign = 1;

  for (int col = 0; col < 4; ++col) {
    int pivot = col;
    for (int row = col + 1; row < 4; ++row) {
      if (std::fabs(a[row][col]) > std::fabs(a[pivot][col])) pivot = row;
    }

    if (std::fabs(a[pivot][col]) < 1.0e-8f) {
      if (det) *det = 0.0f;
      return nullptr;
    }

    if (pivot != col) {
      for (int c = 0; c < 8; ++c) std::swap(a[pivot][c], a[col][c]);
      sign = -sign;
    }

    float pivot_value = a[col][col];
    determinant *= pivot_value;

    for (int c = 0; c < 8; ++c) a[col][c] /= pivot_value;

    for (int row = 0; row < 4; ++row) {
      if (row == col) continue;
      float factor = a[row][col];
      for (int c = 0; c < 8; ++c) {
        a[row][c] -= factor * a[col][c];
      }
    }
  }

  determinant *= static_cast<float>(sign);
  if (det) *det = determinant;

  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) out->m[r][c] = a[r][4 + c];
  }
  return out;
}

D3DXMATRIX* D3DXMatrixLookAtLH(D3DXMATRIX* out,
                               const D3DXVECTOR3* eye,
                               const D3DXVECTOR3* at,
                               const D3DXVECTOR3* up) {
  if (!out || !eye || !at || !up) return nullptr;

  D3DXVECTOR3 z = Normalize3(*at - *eye);
  D3DXVECTOR3 x = Normalize3(Cross3(*up, z));
  D3DXVECTOR3 y = Cross3(z, x);

  out->_11 = x.x;
  out->_12 = y.x;
  out->_13 = z.x;
  out->_14 = 0.0f;

  out->_21 = x.y;
  out->_22 = y.y;
  out->_23 = z.y;
  out->_24 = 0.0f;

  out->_31 = x.z;
  out->_32 = y.z;
  out->_33 = z.z;
  out->_34 = 0.0f;

  out->_41 = -Dot3(x, *eye);
  out->_42 = -Dot3(y, *eye);
  out->_43 = -Dot3(z, *eye);
  out->_44 = 1.0f;
  return out;
}

D3DXMATRIX* D3DXMatrixPerspectiveFovLH(D3DXMATRIX* out, float fovy, float aspect, float zn, float zf) {
  if (!out || aspect == 0.0f || (zf - zn) == 0.0f) return nullptr;

  float y_scale = 1.0f / std::tan(fovy * 0.5f);
  float x_scale = y_scale / aspect;

  std::memset(out, 0, sizeof(*out));
  out->_11 = x_scale;
  out->_22 = y_scale;
  out->_33 = zf / (zf - zn);
  out->_34 = 1.0f;
  out->_43 = (-zn * zf) / (zf - zn);
  return out;
}

D3DXMATRIX* D3DXMatrixRotationX(D3DXMATRIX* out, float angle) {
  if (!out) return nullptr;
  float c = std::cos(angle);
  float s = std::sin(angle);
  D3DXMatrixIdentity(out);
  out->_22 = c;
  out->_23 = s;
  out->_32 = -s;
  out->_33 = c;
  return out;
}

D3DXMATRIX* D3DXMatrixRotationY(D3DXMATRIX* out, float angle) {
  if (!out) return nullptr;
  float c = std::cos(angle);
  float s = std::sin(angle);
  D3DXMatrixIdentity(out);
  out->_11 = c;
  out->_13 = -s;
  out->_31 = s;
  out->_33 = c;
  return out;
}

D3DXMATRIX* D3DXMatrixRotationZ(D3DXMATRIX* out, float angle) {
  if (!out) return nullptr;
  float c = std::cos(angle);
  float s = std::sin(angle);
  D3DXMatrixIdentity(out);
  out->_11 = c;
  out->_12 = s;
  out->_21 = -s;
  out->_22 = c;
  return out;
}

D3DXMATRIX* D3DXMatrixRotationAxis(D3DXMATRIX* out, const D3DXVECTOR3* axis, float angle) {
  if (!out || !axis) return nullptr;
  D3DXVECTOR3 a = Normalize3(*axis);
  float c = std::cos(angle);
  float s = std::sin(angle);
  float t = 1.0f - c;

  out->_11 = t * a.x * a.x + c;
  out->_12 = t * a.x * a.y + s * a.z;
  out->_13 = t * a.x * a.z - s * a.y;
  out->_14 = 0.0f;

  out->_21 = t * a.x * a.y - s * a.z;
  out->_22 = t * a.y * a.y + c;
  out->_23 = t * a.y * a.z + s * a.x;
  out->_24 = 0.0f;

  out->_31 = t * a.x * a.z + s * a.y;
  out->_32 = t * a.y * a.z - s * a.x;
  out->_33 = t * a.z * a.z + c;
  out->_34 = 0.0f;

  out->_41 = 0.0f;
  out->_42 = 0.0f;
  out->_43 = 0.0f;
  out->_44 = 1.0f;
  return out;
}

D3DXMATRIX* D3DXMatrixRotationYawPitchRoll(D3DXMATRIX* out, float yaw, float pitch, float roll) {
  if (!out) return nullptr;
  D3DXMATRIX my, mx, mz, tmp;
  D3DXMatrixRotationY(&my, yaw);
  D3DXMatrixRotationX(&mx, pitch);
  D3DXMatrixRotationZ(&mz, roll);
  D3DXMatrixMultiply(&tmp, &mx, &my);
  D3DXMatrixMultiply(out, &mz, &tmp);
  return out;
}

D3DXMATRIX* D3DXMatrixRotationQuaternion(D3DXMATRIX* out, const D3DXQUATERNION* q) {
  if (!out || !q) return nullptr;
  float xx = q->x * q->x;
  float yy = q->y * q->y;
  float zz = q->z * q->z;
  float xy = q->x * q->y;
  float xz = q->x * q->z;
  float yz = q->y * q->z;
  float wx = q->w * q->x;
  float wy = q->w * q->y;
  float wz = q->w * q->z;

  out->_11 = 1.0f - 2.0f * (yy + zz);
  out->_12 = 2.0f * (xy + wz);
  out->_13 = 2.0f * (xz - wy);
  out->_14 = 0.0f;

  out->_21 = 2.0f * (xy - wz);
  out->_22 = 1.0f - 2.0f * (xx + zz);
  out->_23 = 2.0f * (yz + wx);
  out->_24 = 0.0f;

  out->_31 = 2.0f * (xz + wy);
  out->_32 = 2.0f * (yz - wx);
  out->_33 = 1.0f - 2.0f * (xx + yy);
  out->_34 = 0.0f;

  out->_41 = 0.0f;
  out->_42 = 0.0f;
  out->_43 = 0.0f;
  out->_44 = 1.0f;
  return out;
}

D3DXVECTOR3* D3DXVec3TransformCoord(D3DXVECTOR3* out, const D3DXVECTOR3* v, const D3DXMATRIX* m) {
  if (!out || !v || !m) return nullptr;

  float x = v->x * m->_11 + v->y * m->_21 + v->z * m->_31 + m->_41;
  float y = v->x * m->_12 + v->y * m->_22 + v->z * m->_32 + m->_42;
  float z = v->x * m->_13 + v->y * m->_23 + v->z * m->_33 + m->_43;
  float w = v->x * m->_14 + v->y * m->_24 + v->z * m->_34 + m->_44;

  if (std::fabs(w) > 1.0e-7f) {
    float inv = 1.0f / w;
    out->x = x * inv;
    out->y = y * inv;
    out->z = z * inv;
  } else {
    out->x = x;
    out->y = y;
    out->z = z;
  }
  return out;
}

D3DXVECTOR4* D3DXVec3Transform(D3DXVECTOR4* out, const D3DXVECTOR3* v, const D3DXMATRIX* m) {
  if (!out || !v || !m) return nullptr;
  out->x = v->x * m->_11 + v->y * m->_21 + v->z * m->_31 + m->_41;
  out->y = v->x * m->_12 + v->y * m->_22 + v->z * m->_32 + m->_42;
  out->z = v->x * m->_13 + v->y * m->_23 + v->z * m->_33 + m->_43;
  out->w = v->x * m->_14 + v->y * m->_24 + v->z * m->_34 + m->_44;
  return out;
}

D3DXVECTOR3* D3DXVec3Normalize(D3DXVECTOR3* out, const D3DXVECTOR3* v) {
  if (!out || !v) return nullptr;
  *out = Normalize3(*v);
  return out;
}

D3DXVECTOR3* D3DXVec3Cross(D3DXVECTOR3* out, const D3DXVECTOR3* a, const D3DXVECTOR3* b) {
  if (!out || !a || !b) return nullptr;
  *out = Cross3(*a, *b);
  return out;
}

D3DXVECTOR3* D3DXVec3Lerp(D3DXVECTOR3* out, const D3DXVECTOR3* a, const D3DXVECTOR3* b, float t) {
  if (!out || !a || !b) return nullptr;
  t = Clamp01(t);
  out->x = a->x + (b->x - a->x) * t;
  out->y = a->y + (b->y - a->y) * t;
  out->z = a->z + (b->z - a->z) * t;
  return out;
}

float D3DXVec3Length(const D3DXVECTOR3* v) {
  if (!v) return 0.0f;
  return std::sqrt(v->x * v->x + v->y * v->y + v->z * v->z);
}

float D3DXVec3Dot(const D3DXVECTOR3* a, const D3DXVECTOR3* b) {
  if (!a || !b) return 0.0f;
  return Dot3(*a, *b);
}

D3DXVECTOR2* D3DXVec2Normalize(D3DXVECTOR2* out, const D3DXVECTOR2* in) {
  if (!out || !in) return nullptr;
  float len = std::sqrt(in->x * in->x + in->y * in->y);
  if (len <= 1.0e-7f) {
    out->x = out->y = 0.0f;
  } else {
    float inv = 1.0f / len;
    out->x = in->x * inv;
    out->y = in->y * inv;
  }
  return out;
}

float D3DXVec2Length(const D3DXVECTOR2* in) {
  if (!in) return 0.0f;
  return std::sqrt(in->x * in->x + in->y * in->y);
}

D3DXQUATERNION* D3DXQuaternionIdentity(D3DXQUATERNION* out) {
  if (!out) return nullptr;
  out->x = out->y = out->z = 0.0f;
  out->w = 1.0f;
  return out;
}

D3DXQUATERNION* D3DXQuaternionRotationMatrix(D3DXQUATERNION* out, const D3DXMATRIX* m) {
  if (!out || !m) return nullptr;

  float trace = m->_11 + m->_22 + m->_33;
  if (trace > 0.0f) {
    float s = std::sqrt(trace + 1.0f) * 2.0f;
    out->w = 0.25f * s;
    out->x = (m->_23 - m->_32) / s;
    out->y = (m->_31 - m->_13) / s;
    out->z = (m->_12 - m->_21) / s;
  } else if (m->_11 > m->_22 && m->_11 > m->_33) {
    float s = std::sqrt(1.0f + m->_11 - m->_22 - m->_33) * 2.0f;
    out->w = (m->_23 - m->_32) / s;
    out->x = 0.25f * s;
    out->y = (m->_12 + m->_21) / s;
    out->z = (m->_13 + m->_31) / s;
  } else if (m->_22 > m->_33) {
    float s = std::sqrt(1.0f + m->_22 - m->_11 - m->_33) * 2.0f;
    out->w = (m->_31 - m->_13) / s;
    out->x = (m->_12 + m->_21) / s;
    out->y = 0.25f * s;
    out->z = (m->_23 + m->_32) / s;
  } else {
    float s = std::sqrt(1.0f + m->_33 - m->_11 - m->_22) * 2.0f;
    out->w = (m->_12 - m->_21) / s;
    out->x = (m->_13 + m->_31) / s;
    out->y = (m->_23 + m->_32) / s;
    out->z = 0.25f * s;
  }
  return out;
}

D3DXQUATERNION* D3DXQuaternionSlerp(D3DXQUATERNION* out,
                                    const D3DXQUATERNION* q1,
                                    const D3DXQUATERNION* q2,
                                    float t) {
  if (!out || !q1 || !q2) return nullptr;
  t = Clamp01(t);

  float cos_theta = q1->x * q2->x + q1->y * q2->y + q1->z * q2->z + q1->w * q2->w;
  D3DXQUATERNION b = *q2;

  if (cos_theta < 0.0f) {
    cos_theta = -cos_theta;
    b.x = -b.x;
    b.y = -b.y;
    b.z = -b.z;
    b.w = -b.w;
  }

  if (cos_theta > 0.9995f) {
    out->x = q1->x + t * (b.x - q1->x);
    out->y = q1->y + t * (b.y - q1->y);
    out->z = q1->z + t * (b.z - q1->z);
    out->w = q1->w + t * (b.w - q1->w);
    float len = std::sqrt(out->x * out->x + out->y * out->y + out->z * out->z + out->w * out->w);
    if (len > 1.0e-7f) {
      float inv = 1.0f / len;
      out->x *= inv;
      out->y *= inv;
      out->z *= inv;
      out->w *= inv;
    }
    return out;
  }

  float theta = std::acos(cos_theta);
  float sin_theta = std::sin(theta);
  if (sin_theta <= 1.0e-7f) {
    *out = *q1;
    return out;
  }

  float w1 = std::sin((1.0f - t) * theta) / sin_theta;
  float w2 = std::sin(t * theta) / sin_theta;

  out->x = q1->x * w1 + b.x * w2;
  out->y = q1->y * w1 + b.y * w2;
  out->z = q1->z * w1 + b.z * w2;
  out->w = q1->w * w1 + b.w * w2;
  return out;
}

BOOL D3DXIntersectTri(const D3DXVECTOR3* p0,
                      const D3DXVECTOR3* p1,
                      const D3DXVECTOR3* p2,
                      const D3DXVECTOR3* rayPos,
                      const D3DXVECTOR3* rayDir,
                      float* u,
                      float* v,
                      float* dist) {
  if (!p0 || !p1 || !p2 || !rayPos || !rayDir) return FALSE;

  constexpr float eps = 1.0e-7f;
  D3DXVECTOR3 e1 = *p1 - *p0;
  D3DXVECTOR3 e2 = *p2 - *p0;
  D3DXVECTOR3 pvec = Cross3(*rayDir, e2);
  float det = Dot3(e1, pvec);

  if (std::fabs(det) < eps) return FALSE;
  float inv_det = 1.0f / det;

  D3DXVECTOR3 tvec = *rayPos - *p0;
  float tu = Dot3(tvec, pvec) * inv_det;
  if (tu < 0.0f || tu > 1.0f) return FALSE;

  D3DXVECTOR3 qvec = Cross3(tvec, e1);
  float tv = Dot3(*rayDir, qvec) * inv_det;
  if (tv < 0.0f || (tu + tv) > 1.0f) return FALSE;

  float td = Dot3(e2, qvec) * inv_det;
  if (td < 0.0f) return FALSE;

  if (u) *u = tu;
  if (v) *v = tv;
  if (dist) *dist = td;
  return TRUE;
}

D3DXVECTOR3* D3DXVec3Project(D3DXVECTOR3* out,
                             const D3DXVECTOR3* v,
                             const D3DVIEWPORT9* viewport,
                             const D3DXMATRIX* proj,
                             const D3DXMATRIX* view,
                             const D3DXMATRIX* world) {
  if (!out || !v || !viewport || !proj || !view || !world) return nullptr;

  D3DXMATRIX wv, wvp;
  D3DXMatrixMultiply(&wv, world, view);
  D3DXMatrixMultiply(&wvp, &wv, proj);

  D3DXVECTOR4 clip;
  D3DXVec3Transform(&clip, v, &wvp);
  if (std::fabs(clip.w) <= 1.0e-7f) {
    out->x = out->y = out->z = 0.0f;
    return out;
  }

  float inv_w = 1.0f / clip.w;
  float ndc_x = clip.x * inv_w;
  float ndc_y = clip.y * inv_w;
  float ndc_z = clip.z * inv_w;

  out->x = viewport->X + (1.0f + ndc_x) * static_cast<float>(viewport->Width) * 0.5f;
  out->y = viewport->Y + (1.0f - ndc_y) * static_cast<float>(viewport->Height) * 0.5f;
  out->z = viewport->MinZ + ndc_z * (viewport->MaxZ - viewport->MinZ);
  return out;
}

D3DXCOLOR* D3DXColorLerp(D3DXCOLOR* out, const D3DXCOLOR* c1, const D3DXCOLOR* c2, float s) {
  if (!out || !c1 || !c2) return nullptr;
  s = Clamp01(s);
  out->r = c1->r + (c2->r - c1->r) * s;
  out->g = c1->g + (c2->g - c1->g) * s;
  out->b = c1->b + (c2->b - c1->b) * s;
  out->a = c1->a + (c2->a - c1->a) * s;
  return out;
}

D3DXCOLOR* D3DXColorModulate(D3DXCOLOR* out, const D3DXCOLOR* c1, const D3DXCOLOR* c2) {
  if (!out || !c1 || !c2) return nullptr;
  out->r = c1->r * c2->r;
  out->g = c1->g * c2->g;
  out->b = c1->b * c2->b;
  out->a = c1->a * c2->a;
  return out;
}


}  // extern "C"

extern "C" uint32_t wyd_d3d9_shader_file_open_attempts() {
  return static_cast<uint32_t>(g_shader_file_open_attempts);
}

extern "C" uint32_t wyd_d3d9_shader_file_open_success() {
  return static_cast<uint32_t>(g_shader_file_open_success);
}

extern "C" uint32_t wyd_d3d9_shader_file_open_fail() {
  return static_cast<uint32_t>(g_shader_file_open_fail);
}

extern "C" uint32_t wyd_d3d9_shader_file_open_skinmesh() {
  return static_cast<uint32_t>(g_shader_file_open_skinmesh);
}

extern "C" uint32_t wyd_d3d9_shader_file_open_vseffect() {
  return static_cast<uint32_t>(g_shader_file_open_vseffect);
}

extern "C" uint32_t wyd_d3d9_shader_file_open_pseffect() {
  return static_cast<uint32_t>(g_shader_file_open_pseffect);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_attempts() {
  return static_cast<uint32_t>(g_asset_file_open_attempts);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_success() {
  return static_cast<uint32_t>(g_asset_file_open_success);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail() {
  return static_cast<uint32_t>(g_asset_file_open_fail);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_mesh() {
  return static_cast<uint32_t>(g_asset_file_open_fail_mesh);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_env() {
  return static_cast<uint32_t>(g_asset_file_open_fail_env);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_ui() {
  return static_cast<uint32_t>(g_asset_file_open_fail_ui);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_texture() {
  return static_cast<uint32_t>(g_asset_file_open_fail_texture);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_sound() {
  return static_cast<uint32_t>(g_asset_file_open_fail_sound);
}

extern "C" uint32_t wyd_d3d9_asset_file_open_fail_sample_count() {
  return static_cast<uint32_t>(g_asset_file_open_fail_samples.size());
}

extern "C" const char* wyd_d3d9_asset_file_open_fail_sample(uint32_t index) {
  if (index >= g_asset_file_open_fail_samples.size()) return "";
  return g_asset_file_open_fail_samples[index].c_str();
}

extern "C" uint32_t wyd_d3d9_asset_path_fallback_attempts() {
  return static_cast<uint32_t>(g_asset_path_fallback_attempts);
}

extern "C" uint32_t wyd_d3d9_asset_path_fallback_hits() {
  return static_cast<uint32_t>(g_asset_path_fallback_hits);
}

extern "C" uint32_t wyd_d3d9_asset_path_fallback_or010_hits() {
  return static_cast<uint32_t>(g_asset_path_fallback_or010_hits);
}

extern "C" uint32_t wyd_d3d9_asset_path_fallback_sample_count() {
  return static_cast<uint32_t>(g_asset_path_fallback_samples.size());
}

extern "C" const char* wyd_d3d9_asset_path_fallback_sample(uint32_t index) {
  if (index >= g_asset_path_fallback_samples.size()) return "";
  return g_asset_path_fallback_samples[index].c_str();
}
