#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace wyd_compat {

inline bool IsUtf8Continuation(unsigned char b) {
  return (b & 0xC0u) == 0x80u;
}

// Returns the byte length (1..4) of a valid UTF-8 codepoint starting at
// ptr[0] given `avail` remaining bytes, or 0 if invalid / truncated.
inline size_t Utf8CodepointLength(const unsigned char* ptr, size_t avail) {
  if (!ptr || avail == 0) return 0;
  const unsigned char b0 = ptr[0];
  if (b0 <= 0x7Fu) {
    return 1;
  }
  if (b0 >= 0xC2u && b0 <= 0xDFu) {
    if (avail < 2) return 0;
    return IsUtf8Continuation(ptr[1]) ? 2 : 0;
  }
  if (b0 >= 0xE0u && b0 <= 0xEFu) {
    if (avail < 3) return 0;
    const unsigned char b1 = ptr[1];
    const unsigned char b2 = ptr[2];
    if (!IsUtf8Continuation(b1) || !IsUtf8Continuation(b2)) return 0;
    if (b0 == 0xE0u && b1 < 0xA0u) return 0;   // Overlong 3-byte sequence.
    if (b0 == 0xEDu && b1 >= 0xA0u) return 0;  // UTF-16 surrogate half.
    return 3;
  }
  if (b0 >= 0xF0u && b0 <= 0xF4u) {
    if (avail < 4) return 0;
    const unsigned char b1 = ptr[1];
    const unsigned char b2 = ptr[2];
    const unsigned char b3 = ptr[3];
    if (!IsUtf8Continuation(b1) || !IsUtf8Continuation(b2) ||
        !IsUtf8Continuation(b3)) {
      return 0;
    }
    if (b0 == 0xF0u && b1 < 0x90u) return 0;  // Overlong 4-byte sequence.
    if (b0 == 0xF4u && b1 > 0x8Fu) return 0;  // Above U+10FFFF.
    return 4;
  }
  return 0;
}

inline uint32_t DecodeUtf8Codepoint(const unsigned char* ptr,
                                    size_t avail,
                                    size_t* consumed) {
  const size_t len = Utf8CodepointLength(ptr, avail);
  if (consumed) *consumed = len;
  if (len == 1) {
    return static_cast<uint32_t>(ptr[0]);
  }
  if (len == 2) {
    return (static_cast<uint32_t>(ptr[0] & 0x1Fu) << 6) |
           static_cast<uint32_t>(ptr[1] & 0x3Fu);
  }
  if (len == 3) {
    return (static_cast<uint32_t>(ptr[0] & 0x0Fu) << 12) |
           (static_cast<uint32_t>(ptr[1] & 0x3Fu) << 6) |
           static_cast<uint32_t>(ptr[2] & 0x3Fu);
  }
  if (len == 4) {
    return (static_cast<uint32_t>(ptr[0] & 0x07u) << 18) |
           (static_cast<uint32_t>(ptr[1] & 0x3Fu) << 12) |
           (static_cast<uint32_t>(ptr[2] & 0x3Fu) << 6) |
           static_cast<uint32_t>(ptr[3] & 0x3Fu);
  }
  return 0;
}

inline bool IsValidUtf8(const char* bytes,
                        size_t len,
                        bool* has_multibyte = nullptr) {
  if (has_multibyte) *has_multibyte = false;
  if (!bytes || len == 0) return true;
  const auto* u = reinterpret_cast<const unsigned char*>(bytes);
  size_t i = 0;
  while (i < len) {
    const size_t cp_len = Utf8CodepointLength(u + i, len - i);
    if (cp_len == 0) return false;
    if (cp_len > 1 && has_multibyte) *has_multibyte = true;
    i += cp_len;
  }
  return true;
}

// Returns true when `utf8[0..len)` contains at least one valid UTF-8 codepoint
// outside Latin-1 (> U+00FF), such as CJK ideographs or emoji.
inline bool HasNonLatin1Utf8(const char* utf8, size_t len) {
  if (!utf8 || len == 0) return false;
  const auto* u = reinterpret_cast<const unsigned char*>(utf8);
  size_t i = 0;
  while (i < len) {
    size_t consumed = 0;
    const uint32_t cp = DecodeUtf8Codepoint(u + i, len - i, &consumed);
    if (consumed == 0) return false;
    if (cp > 0xFFu) return true;
    i += consumed;
  }
  return false;
}

// Truncates `src` to at most `maxBytes` bytes without ever splitting a
// multi-byte UTF-8 sequence (and strips any incomplete trailing UTF-8 tail).
// Always returns a NUL-terminated std::string with size() <= maxBytes.
inline std::string Utf8SafeTruncate(const char* src, size_t maxBytes) {
  if (!src || maxBytes == 0) return std::string();
  const size_t total = std::strlen(src);
  if (total == 0) return std::string();
  const auto* u = reinterpret_cast<const unsigned char*>(src);

  size_t pos = 0;
  while (pos < total) {
    const unsigned char b0 = u[pos];
    const size_t cp_len = Utf8CodepointLength(u + pos, total - pos);
    if (cp_len > 0) {
      if (pos + cp_len > maxBytes) {
        break;
      }
      pos += cp_len;
      continue;
    }

    // Incomplete or malformed UTF-8 leader at/near the end of the input: stop
    // before it so we never emit a broken half-character.
    if (b0 >= 0xC0u && b0 <= 0xF7u) {
      bool trailing_continuation_only = true;
      for (size_t k = pos + 1; k < total; ++k) {
        if (!IsUtf8Continuation(u[k])) {
          trailing_continuation_only = false;
          break;
        }
      }
      if (trailing_continuation_only) {
        break;
      }
    }

    // Legacy single-byte high character (e.g., Windows-1252 from old data
    // tables) when not part of a truncated UTF-8 tail.
    if (pos + 1 > maxBytes) break;
    pos += 1;
  }
  return std::string(src, pos);
}

inline uint32_t Cp1252ToCodepoint(unsigned char ch) {
  static constexpr uint32_t kCp1252[32] = {
      0x20ACu, 0x0081u, 0x201Au, 0x0192u, 0x201Eu, 0x2026u, 0x2020u, 0x2021u,
      0x02C6u, 0x2030u, 0x0160u, 0x2039u, 0x0152u, 0x008Du, 0x017Du, 0x008Fu,
      0x0090u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du, 0x2022u, 0x2013u, 0x2014u,
      0x02DCu, 0x2122u, 0x0161u, 0x203Au, 0x0153u, 0x009Du, 0x017Eu, 0x0178u,
  };
  if (ch >= 0x80u && ch <= 0x9Fu) {
    return kCp1252[ch - 0x80u];
  }
  return static_cast<uint32_t>(ch);
}

inline void AppendUtf8Codepoint(std::string& out, uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0x10FFFFu) {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}

// Dual-encoding decoder for LPCSTR text coming from both modern UTF-8 input
// (IME, chat, CJK) and legacy Windows-1252 v769 game tables (StrDef/ItemList),
// including mixed strings (e.g. CP-1252 template prefix + UTF-8 CJK name).
// Valid UTF-8 sequences are preserved verbatim; only invalid bytes are decoded
// via Windows-1252 into clean UTF-8.
inline std::string DecodeTextToUtf8(const char* src, size_t len) {
  if (!src || len == 0) return std::string();
  if (IsValidUtf8(src, len)) {
    return std::string(src, len);
  }
  std::string out;
  out.reserve(len + len / 4);
  const auto* u = reinterpret_cast<const unsigned char*>(src);
  size_t i = 0;
  while (i < len) {
    const size_t cp_len = Utf8CodepointLength(u + i, len - i);
    if (cp_len >= 2) {
      out.append(src + i, cp_len);
      i += cp_len;
    } else if (cp_len == 1) {
      out.push_back(src[i]);
      ++i;
    } else {
      AppendUtf8Codepoint(out, Cp1252ToCodepoint(u[i]));
      ++i;
    }
  }
  return out;
}

}  // namespace wyd_compat
