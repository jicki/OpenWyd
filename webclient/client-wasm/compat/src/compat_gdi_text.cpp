#include "compat_internal.h"

#include <emscripten.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using wyd_compat::DibSection;
using wyd_compat::FontInfo;
using wyd_compat::HdcState;
using wyd_compat::HdcStateFor;
using wyd_compat::NewOpaqueHandle;
using wyd_compat::SelectedDibFor;

std::unordered_map<void*, FontInfo> g_font_info;

FontInfo* FontInfoFor(HFONT font) {
  if (!font) return nullptr;
  auto it = g_font_info.find(reinterpret_cast<void*>(font));
  return (it == g_font_info.end()) ? nullptr : &it->second;
}

// ---- stb_truetype font rasterizer ----
// Replaces Canvas 2D; renders glyphs in pure C++ from bundled Tahoma.ttf.

// Forward declare PutDibPixel (defined later in this file)
void PutDibPixel(DibSection* dib, int x, int y, uint32_t color);

std::vector<unsigned char> g_font_file_data;
stbtt_fontinfo g_font_stb;
bool g_font_stb_ok = false;

EM_JS(int, WydBrowserFontReady, (), {
  return Module.__wydBrowserFontReady === true ? 1 : 0;
});

EM_JS(int, WydBrowserCanvasAvailable, (), {
  return (typeof OffscreenCanvas !== 'undefined' ||
          (typeof document !== 'undefined' && typeof document.createElement === 'function'))
      ? 1 : 0;
});

EM_JS(int, WydBrowserMeasureText,
      (const char* utf8_text, int utf8_len, int font_height, int weight, int italic,
       int atlas_scale), {
  if (!utf8_text || utf8_len <= 0) return -1;
  try {
    const value = typeof UTF8ToString === 'function'
        ? UTF8ToString(utf8_text, utf8_len)
        : new TextDecoder('utf-8').decode(HEAPU8.subarray(utf8_text, utf8_text + utf8_len));
    const canvas = Module.__wydFontMeasureCanvas ||
        (Module.__wydFontMeasureCanvas =
          typeof OffscreenCanvas !== 'undefined'
            ? new OffscreenCanvas(16, 16)
            : document.createElement('canvas'));
    const context = canvas.getContext('2d', {alpha: true});
    const scale = Math.max(1, atlas_scale | 0);
    // Win32 CreateFont(12) describes the character cell, while Canvas 12px
    // describes the em square. Tahoma's matching browser em is 5/6 of the
    // GDI cell; keeping that conversion preserves the official text bounds.
    const size = Math.max(1,
        Math.round(Math.abs(font_height | 0) * scale * (5 / 6)));
    const primary = (Module.__wydBrowserFontReady === true && Module.__wydBrowserFontFamily)
        ? ('"' + Module.__wydBrowserFontFamily + '"')
        : 'Tahoma';
    const cjkFallback = Module.__wydBrowserCjkFontStack ||
        '"Noto Sans CJK SC", "Microsoft YaHei", "PingFang SC", "WenQuanYi Micro Hei", "WenQuanYi Zen Hei", sans-serif';
    context.font = (italic ? 'italic ' : '') + Math.max(100, weight | 0) +
        ' ' + size + 'px ' + primary + ', ' + cjkFallback;
    return Math.max(0, Math.round(context.measureText(value).width / scale));
  } catch (_) {
    return -1;
  }
});

EM_JS(void, WydBrowserClearFontSurface,
      (uint32_t* pixels, int width, int height,
       int left, int top, int right, int bottom), {
  if (!pixels || width <= 0 || height <= 0)
    return;
  try {
    const key = pixels >>> 0;
    const surfaces = Module.__wydFontSurfaces;
    if (!surfaces) return;
    let surface = surfaces.get(key);
    if (!surface || surface.width !== width || surface.height !== height) {
      if (Module.__wydBrowserFontReady !== true) return;
      const canvas = typeof OffscreenCanvas !== 'undefined'
          ? new OffscreenCanvas(width, height)
          : document.createElement('canvas');
      canvas.width = width;
      canvas.height = height;
      surface = {canvas, context: canvas.getContext('2d', {alpha: true}), width, height};
      surfaces.set(key, surface);
    }
    const x0 = Math.max(0, left | 0);
    const y0 = Math.max(0, top | 0);
    const x1 = Math.min(width, right | 0);
    const y1 = Math.min(height, bottom | 0);
    if (x1 > x0 && y1 > y0) surface.context.clearRect(x0, y0, x1 - x0, y1 - y0);
  } catch (_) {}
});

EM_JS(void, WydBrowserDropFontSurface, (uint32_t* pixels), {
  if (!pixels) return;
  try {
    const surfaces = Module.__wydFontSurfaces;
    if (surfaces) surfaces.delete(pixels >>> 0);
  } catch (_) {}
});

EM_JS(int, WydBrowserRenderText,
      (uint32_t* pixels, int width, int height, int x, int y,
       const char* utf8_text, int utf8_len, int font_height, int weight, int italic,
       int atlas_scale, int opaque, uint32_t rgb_color), {
  if (!pixels || !utf8_text || utf8_len <= 0)
    return -1;
  try {
    const key = pixels >>> 0;
    const surfaces = Module.__wydFontSurfaces ||
        (Module.__wydFontSurfaces = new Map());
    let surface = surfaces.get(key);
    if (!surface || surface.width !== width || surface.height !== height) {
      const canvas = typeof OffscreenCanvas !== 'undefined'
          ? new OffscreenCanvas(width, height)
          : document.createElement('canvas');
      canvas.width = width;
      canvas.height = height;
      surface = {canvas, context: canvas.getContext('2d', {alpha: true}), width, height};
      surfaces.set(key, surface);
    }
    const value = typeof UTF8ToString === 'function'
        ? UTF8ToString(utf8_text, utf8_len)
        : new TextDecoder('utf-8').decode(HEAPU8.subarray(utf8_text, utf8_text + utf8_len));
    const context = surface.context;
    const scale = Math.max(1, atlas_scale | 0);
    const size = Math.max(1,
        Math.round(Math.abs(font_height | 0) * scale * (5 / 6)));
    const px = (x | 0) * scale;
    const py = (y | 0) * scale;
    const primary = (Module.__wydBrowserFontReady === true && Module.__wydBrowserFontFamily)
        ? ('"' + Module.__wydBrowserFontFamily + '"')
        : 'Tahoma';
    const cjkFallback = Module.__wydBrowserCjkFontStack ||
        '"Noto Sans CJK SC", "Microsoft YaHei", "PingFang SC", "WenQuanYi Micro Hei", "WenQuanYi Zen Hei", sans-serif';
    context.font = (italic ? 'italic ' : '') + Math.max(100, weight | 0) +
        ' ' + size + 'px ' + primary + ', ' + cjkFallback;
    context.textAlign = 'left';
    context.textBaseline = 'top';
    context.globalCompositeOperation = 'source-over';
    const measured = context.measureText(value).width;
    const copyLeft = Math.max(0, px - 2);
    const copyTop = Math.max(0, py - 2);
    const copyRight = Math.min(width, Math.ceil(px + measured + 6));
    const copyBottom = Math.min(height, py + Math.max(size + 6, Math.ceil(size * 1.35) + 2));
    if (opaque && copyRight > copyLeft && copyBottom > copyTop) {
      context.clearRect(copyLeft, copyTop, copyRight - copyLeft, copyBottom - copyTop);
    }
    context.fillStyle = 'rgba(255,255,255,1)';
    context.fillText(value, px, py);
    const colorMask = (rgb_color & 0x00ffffff) >>> 0;
    if (copyRight > copyLeft && copyBottom > copyTop) {
      const image = context.getImageData(
          copyLeft, copyTop, copyRight - copyLeft, copyBottom - copyTop);
      const base = pixels >>> 2;
      const rowWidth = copyRight - copyLeft;
      for (let row = 0; row < copyBottom - copyTop; row += 1) {
        for (let col = 0; col < rowWidth; col += 1) {
          const alpha = image.data[(row * rowWidth + col) * 4 + 3];
          HEAPU32[base + (copyTop + row) * width + copyLeft + col] =
              alpha === 0 ? 0 : ((alpha << 24) | colorMask) >>> 0;
        }
      }
    }
    return Math.max(0, Math.round(measured / scale));
  } catch (_) {
    return -1;
  }
});

void EnsureFontRenderer() {
  if (g_font_stb_ok) return;
  g_font_stb_ok = true;

  FILE* ff = fopen("/Tahoma.ttf", "rb");
  if (!ff) return;
  fseek(ff, 0, SEEK_END);
  long sz = ftell(ff);
  fseek(ff, 0, SEEK_SET);
  g_font_file_data.resize(static_cast<size_t>(sz));
  fread(g_font_file_data.data(), 1, static_cast<size_t>(sz), ff);
  fclose(ff);

  if (!stbtt_InitFont(&g_font_stb, g_font_file_data.data(), 0))
    g_font_file_data.clear();
}

std::vector<int> DecodeTextCodepoints(const char* text, int len) {
  std::vector<int> cps;
  if (!text || len <= 0) return cps;
  const std::string utf8 =
      wyd_compat::DecodeTextToUtf8(text, static_cast<size_t>(len));
  const auto* u = reinterpret_cast<const unsigned char*>(utf8.data());
  const size_t n = utf8.size();
  cps.reserve(n);
  size_t i = 0;
  while (i < n) {
    size_t consumed = 0;
    const uint32_t cp = wyd_compat::DecodeUtf8Codepoint(u + i, n - i, &consumed);
    if (consumed == 0) {
      cps.push_back(static_cast<int>(wyd_compat::Cp1252ToCodepoint(u[i])));
      ++i;
    } else {
      cps.push_back(static_cast<int>(cp));
      i += consumed;
    }
  }
  return cps;
}

int FloorDiv(int value, int divisor) {
  return value >= 0 ? value / divisor
                    : -static_cast<int>((-value + divisor - 1) / divisor);
}

// Returns rendered width.  Writes alpha-blended glyphs into dib->pixels.
int RenderTextToDIB(DibSection* dib, int x, int y,
                    const char* text, int len,
                    FontInfo* finfo, uint32_t text_color) {
  if (!dib || !dib->pixels || !text || len <= 0) return 0;
  EnsureFontRenderer();
  if (g_font_file_data.empty()) return 0;

  const std::vector<int> codepoints = DecodeTextCodepoints(text, len);
  if (codepoints.empty()) return 0;

  const float scale = stbtt_ScaleForPixelHeight(&g_font_stb,
      static_cast<float>(std::abs(finfo ? finfo->height : 14)));
  // stb_truetype does not execute Tahoma's native small-size hinting. Rendering
  // at 3x and box-filtering back to the original metrics keeps the official
  // face and dimensions while avoiding the jagged/noisy single-pixel edges.
  constexpr int kFontOversample = 3;
  const int atlas_scale = wyd_optimized_view_enabled() != 0 ? 2 : 1;
  const float render_scale = scale * static_cast<float>(
      kFontOversample * atlas_scale);
  int ascent_f = 0, descent_f = 0, lg_f = 0;
  stbtt_GetFontVMetrics(&g_font_stb, &ascent_f, &descent_f, &lg_f);
  int baseline = static_cast<int>(std::round(ascent_f * scale * atlas_scale));

  int pen_x = x * atlas_scale;
  int pen_y = y * atlas_scale + baseline;
  int max_pen = pen_x;

  for (size_t i = 0; i < codepoints.size(); ++i) {
    const int codepoint = codepoints[i];
    if (codepoint == '\n' || codepoint == '\r') continue;

    int gw = 0, gh = 0, xoff = 0, yoff = 0;
    unsigned char* glyph = stbtt_GetCodepointBitmap(
        &g_font_stb, 0, render_scale, codepoint, &gw, &gh, &xoff, &yoff);
    if (glyph) {
      const int left = FloorDiv(xoff, kFontOversample);
      const int top = FloorDiv(yoff, kFontOversample);
      const int right = FloorDiv(xoff + gw - 1, kFontOversample);
      const int bottom = FloorDiv(yoff + gh - 1, kFontOversample);
      const int sample_count = kFontOversample * kFontOversample;
      uint8_t tr = static_cast<uint8_t>(text_color);
      uint8_t tg = static_cast<uint8_t>(text_color >> 8);
      uint8_t tb = static_cast<uint8_t>(text_color >> 16);
      for (int row = top; row <= bottom; ++row) {
        for (int col = left; col <= right; ++col) {
          unsigned int coverage = 0;
          for (int sy = 0; sy < kFontOversample; ++sy) {
            const int source_y = row * kFontOversample + sy - yoff;
            if (source_y < 0 || source_y >= gh) continue;
            for (int sx = 0; sx < kFontOversample; ++sx) {
              const int source_x = col * kFontOversample + sx - xoff;
              if (source_x >= 0 && source_x < gw)
                coverage += glyph[source_y * gw + source_x];
            }
          }
          const uint8_t a = static_cast<uint8_t>(
              (coverage + static_cast<unsigned int>(sample_count / 2)) /
              static_cast<unsigned int>(sample_count));
          // Legacy ultimately quantizes this bitmap to A4, where tiny values
          // become detached grey dots.  Optimized uploads A8 and can retain
          // the low-coverage edge samples for substantially smoother Tahoma
          // without changing its 12 px metrics.  The DIB is now cleared for
          // every opaque TextOut call, so these samples cannot be stale rows.
          const uint8_t minimum_coverage =
              wyd_optimized_view_enabled() != 0 ? 8u : 64u;
          if (a < minimum_coverage) continue;
          if (a == 255) {
            PutDibPixel(dib, pen_x + col, pen_y + row, text_color);
          } else {
            uint8_t out_r = (uint8_t)((255u * a + tr * (255u - a)) / 255u);
            uint8_t out_g = (uint8_t)((255u * a + tg * (255u - a)) / 255u);
            uint8_t out_b = (uint8_t)((255u * a + tb * (255u - a)) / 255u);
            PutDibPixel(dib, pen_x + col, pen_y + row,
                         ((uint32_t)a << 24) | ((uint32_t)out_b << 16) |
                         ((uint32_t)out_g << 8) | out_r);
          }
        }
      }
      stbtt_FreeBitmap(glyph, nullptr);
    }

    int advance = 0;
    stbtt_GetCodepointHMetrics(&g_font_stb, codepoint, &advance, nullptr);
    pen_x += static_cast<int>(std::round(advance * scale * atlas_scale));
    if (i + 1 < codepoints.size()) {
      const int next_codepoint = codepoints[i + 1];
      pen_x += static_cast<int>(std::round(
          stbtt_GetCodepointKernAdvance(
              &g_font_stb, codepoint, next_codepoint) *
              scale * atlas_scale));
    }
    if (pen_x > max_pen) max_pen = pen_x;
  }
  return (max_pen - x * atlas_scale) / atlas_scale;
}

// Measure text width (same logic as RenderTextToDIB without drawing).
int MeasureTextWidth(const char* text, int len, FontInfo* finfo) {
  if (!text || len <= 0) return 0;
  const std::string utf8 =
      wyd_compat::DecodeTextToUtf8(text, static_cast<size_t>(len));
  if (utf8.empty()) return 0;

  const bool optimized = wyd_optimized_view_enabled() != 0;
  const bool use_browser =
      (optimized && WydBrowserFontReady()) ||
      (wyd_compat::HasNonLatin1Utf8(utf8.data(), utf8.size()) &&
       WydBrowserCanvasAvailable());
  if (use_browser) {
    const int browser_width = WydBrowserMeasureText(
        utf8.data(),
        static_cast<int>(utf8.size()),
        finfo ? finfo->height : 14,
        finfo ? finfo->weight : 400,
        finfo && finfo->italic ? 1 : 0,
        optimized ? 2 : 1);
    if (browser_width >= 0) return browser_width;
  }
  EnsureFontRenderer();
  if (g_font_file_data.empty()) return len * 8;

  const std::vector<int> codepoints = DecodeTextCodepoints(text, len);
  float scale = stbtt_ScaleForPixelHeight(&g_font_stb,
      static_cast<float>(std::abs(finfo ? finfo->height : 14)));
  int pen_x = 0;
  for (size_t i = 0; i < codepoints.size(); ++i) {
    const int codepoint = codepoints[i];
    if (codepoint == '\n' || codepoint == '\r') continue;
    int advance = 0;
    stbtt_GetCodepointHMetrics(&g_font_stb, codepoint, &advance, nullptr);
    pen_x += static_cast<int>(std::round(advance * scale));
    if (i + 1 < codepoints.size()) {
      const int next_codepoint = codepoints[i + 1];
      pen_x += static_cast<int>(std::round(
          stbtt_GetCodepointKernAdvance(
              &g_font_stb, codepoint, next_codepoint) *
          scale));
    }
  }
  return pen_x;
}


std::array<uint8_t, 7> WydGlyphRows(unsigned char input) {
  const char ch = static_cast<char>(std::toupper(input));
  switch (ch) {
    case 'A': return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    case 'B': return {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
    case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
    case 'D': return {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
    case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
    case 'F': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
    case 'G': return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F};
    case 'H': return {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    case 'I': return {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
    case 'J': return {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C};
    case 'K': return {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
    case 'L': return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
    case 'M': return {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11};
    case 'N': return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
    case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case 'P': return {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
    case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
    case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
    case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
    case 'T': return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case 'V': return {0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04};
    case 'W': return {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
    case 'X': return {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
    case 'Y': return {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
    case 'Z': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
    case '0': return {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
    case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
    case '2': return {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F};
    case '3': return {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E};
    case '4': return {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
    case '5': return {0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E};
    case '6': return {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E};
    case '7': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
    case '8': return {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
    case '9': return {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C};
    case '-': return {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    case '_': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};
    case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    case ',': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x08};
    case ':': return {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00};
    case '/': return {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10};
    case '(': return {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
    case ')': return {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
    case '%': return {0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13};
    case '+': return {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
    case '!': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
    case '?': return {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04};
    case ' ': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    default: return {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
  }
}

void PutDibPixel(DibSection* dib, int x, int y, uint32_t color) {
  if (!dib || !dib->pixels || x < 0 || y < 0 || x >= dib->width || y >= dib->height) return;
  dib->pixels[static_cast<size_t>(y) * static_cast<size_t>(dib->width) + static_cast<size_t>(x)] = color;
}

void DrawFallbackGlyph(DibSection* dib, int x, int y, unsigned char ch, uint32_t color) {
  const auto rows = WydGlyphRows(ch);
  for (int row = 0; row < 7; ++row) {
    for (int col = 0; col < 5; ++col) {
      if ((rows[row] & (1u << (4 - col))) != 0u) {
        PutDibPixel(dib, x + col, y + row + 2, color);
      }
    }
  }
}


}  // namespace

namespace wyd_compat {

bool IsKnownFontHandle(HGDIOBJ obj) {
  return g_font_info.find(reinterpret_cast<void*>(obj)) != g_font_info.end();
}

void DeleteFontHandle(HGDIOBJ obj) {
  g_font_info.erase(reinterpret_cast<void*>(obj));
}

bool BrowserFontReady() {
  return WydBrowserFontReady() != 0;
}

void BrowserClearFontSurface(uint32_t* pixels, int width, int height,
                             int left, int top, int right, int bottom) {
  WydBrowserClearFontSurface(pixels, width, height, left, top, right, bottom);
}

void BrowserDropFontSurface(uint32_t* pixels) {
  WydBrowserDropFontSurface(pixels);
}

}  // namespace wyd_compat

namespace {

std::string g_utf8_truncate_scratch;
std::string g_utf8_decode_scratch;
int g_raster_probe_width = 0;
int g_raster_probe_height = 0;
int g_raster_probe_lit_pixels = 0;
uint32_t g_raster_probe_hash = 0;
int g_atlas_reuse_first_width = 0;
int g_atlas_reuse_second_width = 0;
int g_atlas_reuse_first_lit = 0;
int g_atlas_reuse_second_lit = 0;
int g_atlas_reuse_ghost_pixels = 0;
int g_atlas_reuse_exact_match = 0;

}  // namespace

extern "C" {

HFONT CreateFontA(int nHeight, int nWidth, int nEscapement, int nOrientation,
                  int fnWeight, DWORD fdwItalic, DWORD, DWORD,
                  DWORD fdwCharSet, DWORD, DWORD,
                  DWORD, DWORD, LPCSTR lpszFace) {
  (void)nWidth; (void)nEscapement; (void)nOrientation;
  auto* h = NewOpaqueHandle();
  FontInfo info;
  info.face_name = (lpszFace && lpszFace[0]) ? lpszFace : "Tahoma";
  info.height = nHeight;
  info.weight = fnWeight;
  info.italic = (fdwItalic != 0);
  g_font_info[reinterpret_cast<void*>(h)] = info;
  return reinterpret_cast<HFONT>(h);
}

COLORREF SetTextColor(HDC hdc, COLORREF color) {
  HdcState* state = HdcStateFor(hdc);
  const COLORREF old = state ? state->text_color : color;
  if (state) state->text_color = color;
  return old;
}
COLORREF SetBkColor(HDC hdc, COLORREF color) {
  HdcState* state = HdcStateFor(hdc);
  const COLORREF old = state ? state->bk_color : color;
  if (state) state->bk_color = color;
  return old;
}
int SetBkMode(HDC hdc, int mode) {
  HdcState* state = HdcStateFor(hdc);
  const int old = state ? state->bk_mode : mode;
  if (state) state->bk_mode = mode;
  return old;
}
BOOL TextOutA(HDC hdc, int x, int y, LPCSTR text, int count) {
  if (!text) return FALSE;
  HdcState* state = HdcStateFor(hdc);
  DibSection* dib = SelectedDibFor(hdc);
  if (!state || !dib || !dib->pixels) return TRUE;
  int chars = count;
  if (chars < 0) chars = static_cast<int>(std::strlen(text));
  chars = std::max(0, chars);
  if (chars == 0) return TRUE;

  FontInfo* finfo = FontInfoFor(state->font);
  const bool optimized = wyd_optimized_view_enabled() != 0;
  const int atlas_scale = optimized ? 2 : 1;
  const uint32_t rgb_color = static_cast<uint32_t>(state->text_color & 0x00FFFFFFu);
  const uint32_t text_color = 0xFF000000u | rgb_color;
  const std::string utf8 =
      wyd_compat::DecodeTextToUtf8(text, static_cast<size_t>(chars));
  const bool use_browser =
      !utf8.empty() &&
      ((optimized && WydBrowserFontReady()) ||
       (wyd_compat::HasNonLatin1Utf8(utf8.data(), utf8.size()) &&
        WydBrowserCanvasAvailable()));
  if (state->bk_mode == OPAQUE) {
    // TMFont2 reuses a DIB atlas and erases each line with an opaque run of
    // spaces before drawing the new text.  The old stub ignored bk_mode, so
    // the extra scanline copied by TMFont2 retained descenders from the
    // previous string and showed up as a noisy underline in WebGL.
    const int clear_width = MeasureTextWidth(text, chars, finfo) * atlas_scale;
    const int clear_height = (std::abs(finfo ? finfo->height : 14) + 1) * atlas_scale;
    const int left = std::max(0, x * atlas_scale);
    const int top = std::max(0, y * atlas_scale);
    const int right = std::min(dib->width, x * atlas_scale + clear_width);
    const int bottom = std::min(dib->height, y * atlas_scale + clear_height);
    for (int row = top; row < bottom; ++row) {
      std::fill_n(
          dib->pixels + static_cast<size_t>(row) * static_cast<size_t>(dib->width) +
              static_cast<size_t>(left),
          std::max(0, right - left),
          0u);
    }
    if (!use_browser) {
      WydBrowserClearFontSurface(
          dib->pixels, dib->width, dib->height, left, top, right, bottom);
    }
  }
  if (use_browser) {
    const int browser_width = WydBrowserRenderText(
        dib->pixels,
        dib->width,
        dib->height,
        x,
        y,
        utf8.data(),
        static_cast<int>(utf8.size()),
        finfo ? finfo->height : 14,
        finfo ? finfo->weight : 400,
        finfo && finfo->italic ? 1 : 0,
        atlas_scale,
        state->bk_mode == OPAQUE ? 1 : 0,
        rgb_color);
    if (browser_width >= 0) return TRUE;
  }
  RenderTextToDIB(dib, x, y, text, chars, finfo, text_color);
  return TRUE;
}
BOOL GetTextExtentPoint32A(HDC hdc, LPCSTR lpString, int c, SIZE* pSize) {
  if (!pSize) return FALSE;
  int chars = c;
  if (chars < 0 && lpString) chars = static_cast<int>(std::strlen(lpString));
  if (chars < 0) chars = 0;
  if (chars == 0) {
    pSize->cx = 0;
    pSize->cy = 0;
    return TRUE;
  }
  HdcState* state = HdcStateFor(hdc);
  FontInfo* finfo = state ? FontInfoFor(state->font) : nullptr;
  pSize->cx = MeasureTextWidth(lpString, chars, finfo);
  int font_h = finfo ? std::abs(finfo->height) : 14;
  pSize->cy = font_h + 4;
  return TRUE;
}

const char* wyd_compat_utf8_safe_truncate(const char* src, int max_bytes) {
  const size_t limit = max_bytes > 0 ? static_cast<size_t>(max_bytes) : 0u;
  g_utf8_truncate_scratch = wyd_compat::Utf8SafeTruncate(src, limit);
  return g_utf8_truncate_scratch.c_str();
}

const char* wyd_compat_decode_text_to_utf8(const char* raw_bytes, int len) {
  if (!raw_bytes || len <= 0) {
    g_utf8_decode_scratch.clear();
    return g_utf8_decode_scratch.c_str();
  }
  g_utf8_decode_scratch =
      wyd_compat::DecodeTextToUtf8(raw_bytes, static_cast<size_t>(len));
  return g_utf8_decode_scratch.c_str();
}

int wyd_compat_measure_utf8_text(const char* text, int font_height) {
  if (!text || !*text) return 0;
  HDC hdc = CreateCompatibleDC(nullptr);
  const int height = font_height != 0 ? font_height : 14;
  HFONT font = CreateFontA(height, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 0, 0, "Tahoma");
  SelectObject(hdc, font);
  SIZE sz{0, 0};
  GetTextExtentPoint32A(hdc, text, static_cast<int>(std::strlen(text)), &sz);
  DeleteObject(font);
  DeleteDC(hdc);
  return static_cast<int>(sz.cx);
}

int wyd_compat_rasterize_utf8_probe(const char* text, int font_height) {
  g_raster_probe_width = 0;
  g_raster_probe_height = 0;
  g_raster_probe_lit_pixels = 0;
  g_raster_probe_hash = 0;
  if (!text || !*text) return 0;

  constexpr int kProbeWidth = 512;
  constexpr int kProbeHeight = 64;
  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = kProbeWidth;
  bmi.bmiHeader.biHeight = -kProbeHeight;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = 0;

  HDC hdc = CreateCompatibleDC(nullptr);
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(hdc, &bmi, 0, &bits, nullptr, 0);
  const int height = font_height != 0 ? font_height : 14;
  HFONT font = CreateFontA(height, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 0, 0, "Tahoma");
  SelectObject(hdc, bmp);
  SelectObject(hdc, font);
  SetTextColor(hdc, static_cast<COLORREF>(0x00FFFFFF));
  SetBkColor(hdc, 0);
  SetBkMode(hdc, OPAQUE);

  const int len = static_cast<int>(std::strlen(text));
  SIZE sz{0, 0};
  GetTextExtentPoint32A(hdc, text, len, &sz);
  TextOutA(hdc, 2, 2, text, len);

  int lit_pixels = 0;
  uint32_t hash = 2166136261u;
  if (bits) {
    const auto* pixels = static_cast<const uint32_t*>(bits);
    const size_t total = static_cast<size_t>(kProbeWidth) * static_cast<size_t>(kProbeHeight);
    for (size_t i = 0; i < total; ++i) {
      const uint32_t px = pixels[i];
      const uint8_t alpha = static_cast<uint8_t>((px >> 24) & 0xFFu);
      if (alpha > 0u) {
        ++lit_pixels;
      }
      hash ^= px;
      hash *= 16777619u;
    }
  }

  g_raster_probe_width = static_cast<int>(sz.cx);
  g_raster_probe_height = static_cast<int>(sz.cy);
  g_raster_probe_lit_pixels = lit_pixels;
  g_raster_probe_hash = hash;

  DeleteObject(bmp);
  DeleteObject(font);
  DeleteDC(hdc);
  return lit_pixels;
}

int wyd_compat_rasterize_probe_width() { return g_raster_probe_width; }
int wyd_compat_rasterize_probe_height() { return g_raster_probe_height; }
int wyd_compat_rasterize_probe_lit_pixels() { return g_raster_probe_lit_pixels; }
unsigned int wyd_compat_rasterize_probe_hash() { return g_raster_probe_hash; }

int wyd_compat_rasterize_atlas_reuse_probe(const char* first_text,
                                           const char* second_text,
                                           int font_height) {
  g_atlas_reuse_first_width = 0;
  g_atlas_reuse_second_width = 0;
  g_atlas_reuse_first_lit = 0;
  g_atlas_reuse_second_lit = 0;
  g_atlas_reuse_ghost_pixels = -1;
  g_atlas_reuse_exact_match = 0;
  if (!first_text || !*first_text || !second_text || !*second_text) return -1;

  constexpr int kProbeWidth = 512;
  constexpr int kProbeHeight = 64;
  const int height = font_height != 0 ? font_height : 14;
  const int atlas_scale = wyd_optimized_view_enabled() != 0 ? 2 : 1;

  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = kProbeWidth;
  bmi.bmiHeader.biHeight = -kProbeHeight;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = 0;

  HDC hdc = CreateCompatibleDC(nullptr);
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(hdc, &bmi, 0, &bits, nullptr, 0);
  HFONT font = CreateFontA(height, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 0, 0, "Tahoma");
  SelectObject(hdc, bmp);
  SelectObject(hdc, font);
  SetTextColor(hdc, static_cast<COLORREF>(0x00FFFFFF));
  SetBkColor(hdc, 0);
  SetBkMode(hdc, OPAQUE);

  auto count_and_hash = [](const void* raw_bits, int tail_start_x, int* out_lit, int* out_tail) -> uint32_t {
    int lit = 0;
    int tail = 0;
    uint32_t hash = 2166136261u;
    if (raw_bits) {
      const auto* pixels = static_cast<const uint32_t*>(raw_bits);
      for (int y = 0; y < kProbeHeight; ++y) {
        for (int x = 0; x < kProbeWidth; ++x) {
          const uint32_t px = pixels[static_cast<size_t>(y) * kProbeWidth + static_cast<size_t>(x)];
          const uint8_t alpha = static_cast<uint8_t>((px >> 24) & 0xFFu);
          if (alpha > 0u) {
            ++lit;
            if (x >= tail_start_x) ++tail;
          }
          hash ^= px;
          hash *= 16777619u;
        }
      }
    }
    if (out_lit) *out_lit = lit;
    if (out_tail) *out_tail = tail;
    return hash;
  };

  // Pass 1: Draw wide first_text onto DIB (creating OffscreenCanvas surface).
  RECT full_rect{0, 0, kProbeWidth, kProbeHeight};
  FillRect(hdc, &full_rect, nullptr);
  const int first_len = static_cast<int>(std::strlen(first_text));
  SIZE first_sz{0, 0};
  GetTextExtentPoint32A(hdc, first_text, first_len, &first_sz);
  TextOutA(hdc, 2, 2, first_text, first_len);
  int first_lit = 0;
  count_and_hash(bits, kProbeWidth, &first_lit, nullptr);

  // Pass 2: Reuse the SAME DIB exactly like TMFont2 (FillRect + opaque spaces + shorter second_text).
  FillRect(hdc, &full_rect, nullptr);
  const char kSpaces[] = "                                            ";
  TextOutA(hdc, 2, 2, kSpaces, static_cast<int>(sizeof(kSpaces) - 1));
  const int second_len = static_cast<int>(std::strlen(second_text));
  SIZE second_sz{0, 0};
  GetTextExtentPoint32A(hdc, second_text, second_len, &second_sz);
  TextOutA(hdc, 2, 2, second_text, second_len);

  const int tail_start_x = std::min(kProbeWidth, (2 + static_cast<int>(second_sz.cx) + 6) * atlas_scale);
  int second_lit = 0;
  int ghost_pixels = 0;
  const uint32_t reused_hash = count_and_hash(bits, tail_start_x, &second_lit, &ghost_pixels);

  // Pass 3: Render second_text onto a fresh DIB to confirm bit-exact equality (zero ghosting anywhere).
  HDC hdc_fresh = CreateCompatibleDC(nullptr);
  void* bits_fresh = nullptr;
  HBITMAP bmp_fresh = CreateDIBSection(hdc_fresh, &bmi, 0, &bits_fresh, nullptr, 0);
  SelectObject(hdc_fresh, bmp_fresh);
  SelectObject(hdc_fresh, font);
  SetTextColor(hdc_fresh, static_cast<COLORREF>(0x00FFFFFF));
  SetBkColor(hdc_fresh, 0);
  SetBkMode(hdc_fresh, OPAQUE);
  FillRect(hdc_fresh, &full_rect, nullptr);
  TextOutA(hdc_fresh, 2, 2, second_text, second_len);
  const uint32_t fresh_hash = count_and_hash(bits_fresh, kProbeWidth, nullptr, nullptr);

  g_atlas_reuse_first_width = static_cast<int>(first_sz.cx);
  g_atlas_reuse_second_width = static_cast<int>(second_sz.cx);
  g_atlas_reuse_first_lit = first_lit;
  g_atlas_reuse_second_lit = second_lit;
  g_atlas_reuse_ghost_pixels = ghost_pixels;
  g_atlas_reuse_exact_match = (reused_hash == fresh_hash) ? 1 : 0;

  DeleteObject(bmp_fresh);
  DeleteDC(hdc_fresh);
  DeleteObject(bmp);
  DeleteObject(font);
  DeleteDC(hdc);
  return ghost_pixels;
}

int wyd_compat_atlas_reuse_first_width() { return g_atlas_reuse_first_width; }
int wyd_compat_atlas_reuse_second_width() { return g_atlas_reuse_second_width; }
int wyd_compat_atlas_reuse_first_lit() { return g_atlas_reuse_first_lit; }
int wyd_compat_atlas_reuse_second_lit() { return g_atlas_reuse_second_lit; }
int wyd_compat_atlas_reuse_ghost_pixels() { return g_atlas_reuse_ghost_pixels; }
int wyd_compat_atlas_reuse_exact_match() { return g_atlas_reuse_exact_match; }

}  // extern "C"
