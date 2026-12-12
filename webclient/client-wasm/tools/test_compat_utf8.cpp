#include "../compat/src/compat_utf8.h"

#include <cassert>
#include <cstdio>
#include <string>

static void AssertEq(const std::string& actual,
                     const std::string& expected,
                     const char* label) {
  if (actual != expected) {
    std::fprintf(stderr,
                 "FAIL [%s]: expected (%zu bytes)='%s', actual (%zu bytes)='%s'\n",
                 label,
                 expected.size(),
                 expected.c_str(),
                 actual.size(),
                 actual.c_str());
    std::abort();
  }
}

int main() {
  using wyd_compat::DecodeTextToUtf8;
  using wyd_compat::HasNonLatin1Utf8;
  using wyd_compat::IsValidUtf8;
  using wyd_compat::Utf8SafeTruncate;

  // 1. Nullptr, empty, zero maxBytes edge cases.
  AssertEq(Utf8SafeTruncate(nullptr, 10), "", "nullptr");
  AssertEq(Utf8SafeTruncate("", 10), "", "empty");
  AssertEq(Utf8SafeTruncate("Warrior", 0), "", "ascii-max0");
  AssertEq(Utf8SafeTruncate("Warrior", 4), "Warr", "ascii-max4");
  AssertEq(Utf8SafeTruncate("Warrior", 64), "Warrior", "ascii-full");

  // 2. 3-byte CJK ("战士测试" = 12 UTF-8 bytes: 4 x 3 bytes).
  const char* kZh = "\xE6\x88\x98\xE5\xA3\xAB\xE6\xB5\x8B\xE8\xAF\x95";  // 战士测试
  const char* kZh1 = "\xE6\x88\x98";                                      // 战
  const char* kZh2 = "\xE6\x88\x98\xE5\xA3\xAB";                          // 战士
  const char* kZh3 = "\xE6\x88\x98\xE5\xA3\xAB\xE6\xB5\x8B";              // 战士测
  AssertEq(Utf8SafeTruncate(kZh, 0), "", "cjk-max0");
  AssertEq(Utf8SafeTruncate(kZh, 1), "", "cjk-max1");
  AssertEq(Utf8SafeTruncate(kZh, 2), "", "cjk-max2");
  AssertEq(Utf8SafeTruncate(kZh, 3), kZh1, "cjk-max3");
  AssertEq(Utf8SafeTruncate(kZh, 4), kZh1, "cjk-max4");
  AssertEq(Utf8SafeTruncate(kZh, 5), kZh1, "cjk-max5");
  AssertEq(Utf8SafeTruncate(kZh, 6), kZh2, "cjk-max6");
  AssertEq(Utf8SafeTruncate(kZh, 7), kZh2, "cjk-max7");
  AssertEq(Utf8SafeTruncate(kZh, 11), kZh3, "cjk-max11");
  AssertEq(Utf8SafeTruncate(kZh, 12), kZh, "cjk-max12");
  AssertEq(Utf8SafeTruncate(kZh, 100), kZh, "cjk-max100");

  // 3. 2-byte Portuguese accented letters ("Poção" = P(1) o(1) ç(2) ã(2) o(1) = 7 bytes).
  const char* kPt = "Po\xC3\xA7\xC3\xA3o";  // Poção
  AssertEq(Utf8SafeTruncate(kPt, 2), "Po", "pt-max2");
  AssertEq(Utf8SafeTruncate(kPt, 3), "Po", "pt-max3-no-split-cedilla");
  AssertEq(Utf8SafeTruncate(kPt, 4), "Po\xC3\xA7", "pt-max4");
  AssertEq(Utf8SafeTruncate(kPt, 5), "Po\xC3\xA7", "pt-max5-no-split-atilde");
  AssertEq(Utf8SafeTruncate(kPt, 6), "Po\xC3\xA7\xC3\xA3", "pt-max6");
  AssertEq(Utf8SafeTruncate(kPt, 7), kPt, "pt-max7");

  // 4. 4-byte emoji ("😀战" = 4 + 3 = 7 bytes).
  const char* kEmojiZh = "\xF0\x9F\x98\x80\xE6\x88\x98";
  AssertEq(Utf8SafeTruncate(kEmojiZh, 1), "", "emoji-max1");
  AssertEq(Utf8SafeTruncate(kEmojiZh, 3), "", "emoji-max3");
  AssertEq(Utf8SafeTruncate(kEmojiZh, 4), "\xF0\x9F\x98\x80", "emoji-max4");
  AssertEq(Utf8SafeTruncate(kEmojiZh, 6), "\xF0\x9F\x98\x80", "emoji-max6");
  AssertEq(Utf8SafeTruncate(kEmojiZh, 7), kEmojiZh, "emoji-max7");

  // 5. Already-truncated trailing UTF-8 sequence is stripped safely.
  const char* kBrokenTail = "\xE6\x88\x98\xE5\xA3";  // "战" + 2 of 3 bytes of "士"
  AssertEq(Utf8SafeTruncate(kBrokenTail, 10), kZh1, "broken-tail");

  // 6. Dual-encoding detection: valid UTF-8 stays UTF-8, legacy Windows-1252 converts cleanly.
  bool has_mb = false;
  assert(IsValidUtf8(kZh, 12, &has_mb) && has_mb);
  assert(HasNonLatin1Utf8(kZh, 12));
  assert(IsValidUtf8(kPt, 7, &has_mb) && has_mb);
  assert(!HasNonLatin1Utf8(kPt, 7));

  AssertEq(DecodeTextToUtf8(kZh, 12), kZh, "decode-utf8-zh");
  AssertEq(DecodeTextToUtf8(kPt, 7), kPt, "decode-utf8-pt");
  AssertEq(DecodeTextToUtf8("Warrior Test", 12), "Warrior Test", "decode-ascii");

  // Legacy Windows-1252 "Poção de Força" (ç=0xE7, ã=0xE3).
  const char kLegacyPt[] = {'P', 'o', '\xE7', '\xE3', 'o', ' ', 'd', 'e', ' ', 'F', 'o', 'r', '\xE7', 'a', '\0'};
  assert(!IsValidUtf8(kLegacyPt, sizeof(kLegacyPt) - 1, &has_mb));
  AssertEq(DecodeTextToUtf8(kLegacyPt, sizeof(kLegacyPt) - 1),
           "Po\xC3\xA7\xC3\xA3o de For\xC3\xA7" "a",
           "decode-cp1252-pt");

  // Legacy CP-1252 0x80..0x9F range: € (0x80 -> U+20AC = E2 82 AC), ™ (0x99 -> U+2122 = E2 84 A2).
  const char kLegacyEuro[] = {'\x80', '1', '0', '\x99', '\0'};
  AssertEq(DecodeTextToUtf8(kLegacyEuro, 4), "\xE2\x82\xAC" "10" "\xE2\x84\xA2", "decode-cp1252-special");

  // 7. Mixed CP-1252 + UTF-8 string (e.g. legacy Portuguese label + UTF-8 CJK player/item name).
  const char kMixedCp1252Utf8[] = "Po\xE7\xE3o: \xE6\x88\x98\xE5\xA3\xAB";
  assert(!IsValidUtf8(kMixedCp1252Utf8, sizeof(kMixedCp1252Utf8) - 1, &has_mb));
  AssertEq(DecodeTextToUtf8(kMixedCp1252Utf8, sizeof(kMixedCp1252Utf8) - 1),
           "Po\xC3\xA7\xC3\xA3o: \xE6\x88\x98\xE5\xA3\xAB",
           "decode-mixed-cp1252-and-utf8");

  // Mixed UTF-8 CJK prefix + legacy CP-1252 suffix ("战士 - Força").
  const char kMixedUtf8ThenCp1252[] = "\xE6\x88\x98\xE5\xA3\xAB - For\xE7" "a";
  AssertEq(DecodeTextToUtf8(kMixedUtf8ThenCp1252, sizeof(kMixedUtf8ThenCp1252) - 1),
           "\xE6\x88\x98\xE5\xA3\xAB - For\xC3\xA7" "a",
           "decode-mixed-utf8-then-cp1252");

  std::printf("ALL compat_utf8 tests PASSED\n");
  return 0;
}
