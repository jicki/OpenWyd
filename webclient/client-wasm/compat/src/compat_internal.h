#pragma once

#include "windows.h"
#include "d3d9.h"
#include "d3dx9.h"
#include "dinput.h"
#include "dsound.h"
#include "io.h"
#include "iphlpapi.h"
#include "mmsystem.h"
#include "objbase.h"
#include "shellapi.h"
#include "WinInet.h"
#include "winsock2.h"

#include "compat_utf8.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>

extern "C" int wyd_optimized_view_enabled();
extern "C" int wyd_optimized_quality_profile();
extern "C" int wyd_optimized_css_width();
extern "C" int wyd_optimized_css_height();
extern "C" float wyd_optimized_world_scale();
extern "C" int wyd_get_scene_type();

namespace wyd_compat {

constexpr DWORD kFileAttributeDirectory = 0x00000010;
constexpr DWORD kFileAttributeNormal = 0x00000080;
constexpr int kDefaultWidth = 1024;
constexpr int kDefaultHeight = 768;

struct DibSection {
  int width = 0;
  int height = 0;
  int bits_per_pixel = 0;
  uint32_t* pixels = nullptr;
};

struct FontInfo {
  std::string face_name;
  int height = 14;
  int weight = 400;
  bool italic = false;
};

struct HdcState {
  HBITMAP bitmap = nullptr;
  HFONT font = nullptr;
  COLORREF text_color = 0x00FFFFFF;
  COLORREF bk_color = 0;
  int bk_mode = 2;
};

class ComRefBase {
 public:
  virtual ~ComRefBase() = default;
  ULONG AddRefImpl() { return ++ref_count_; }
  ULONG ReleaseImpl() {
    ULONG v = --ref_count_;
    if (v == 0) delete this;
    return v;
  }
  HRESULT QueryInterfaceImpl(void** ppvObject) {
    if (!ppvObject) return E_POINTER;
    *ppvObject = this;
    AddRefImpl();
    return S_OK;
  }

 private:
  std::atomic<ULONG> ref_count_{1};
};

inline bool WydGuidEquals(REFGUID lhs, REFGUID rhs) {
  return std::memcmp(&lhs, &rhs, sizeof(GUID)) == 0;
}

// Core OS/file/handle helpers defined in win32_emscripten_stubs.cpp.
void* NewOpaqueHandle();
void SetLastErr(DWORD err);
DWORD MillisecondsSinceStart();
bool IsNullOrEmpty(const char* s);
std::string NormalizeWinPath(const char* raw);
std::string ToLowerCopy(const std::string& src);
void TrackAssetFileOpen(const char* raw_path, bool success);
std::filesystem::path ResolveCaseInsensitivePath(const char* raw_path);
std::string ConsumeLastClosedDebugSourcePath();
void ResetAssetFileTelemetry();

HdcState* HdcStateFor(HDC hdc);
DibSection* SelectedDibFor(HDC hdc);

// GDI font registry & browser font helpers defined in compat_gdi_text.cpp.
bool IsKnownFontHandle(HGDIOBJ obj);
void DeleteFontHandle(HGDIOBJ obj);
bool BrowserFontReady();
void BrowserClearFontSurface(uint32_t* pixels, int width, int height,
                             int left, int top, int right, int bottom);
void BrowserDropFontSurface(uint32_t* pixels);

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

inline uint32_t ComputeTextureCategoryFlags(const std::string& path) {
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

inline float Clamp01(float v) {
  if (v < 0.0f) return 0.0f;
  if (v > 1.0f) return 1.0f;
  return v;
}

inline float Dot3(const D3DXVECTOR3& a, const D3DXVECTOR3& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline D3DXVECTOR3 Cross3(const D3DXVECTOR3& a, const D3DXVECTOR3& b) {
  return D3DXVECTOR3(
      a.y * b.z - a.z * b.y,
      a.z * b.x - a.x * b.z,
      a.x * b.y - a.y * b.x);
}

inline D3DXVECTOR3 Normalize3(const D3DXVECTOR3& v) {
  const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
  if (len <= 1e-6f) return D3DXVECTOR3(0.0f, 0.0f, 0.0f);
  const float inv = 1.0f / len;
  return D3DXVECTOR3(v.x * inv, v.y * inv, v.z * inv);
}

// Input subsystem helpers defined in compat_input.cpp.
void WydInputKeyEvent(unsigned int msg, unsigned int key);
short WydInputKeyQuery(int key);
void WydDInputMouseEvent(unsigned int msg, unsigned int wParam, int x, int y, int wheel_delta);
HRESULT WydCopyDInputMouseState(DWORD cbData, LPVOID lpvData);

}  // namespace wyd_compat
