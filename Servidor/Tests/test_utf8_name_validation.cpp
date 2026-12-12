#include "test_runner.h"
#include "WydM/Utf8Name.h"

#include <cstring>

TEST_CASE(Utf8NameValidationAcceptsChineseAndAsciiNames) {
    // 龙战神 (9 UTF-8 bytes)
    const char longZhanShen[] = "\xE9\xBE\x99\xE6\x88\x98\xE7\xA5\x9E";
    // 测试战士 (12 UTF-8 bytes)
    const char ceShiZhanShi[] = "\xE6\xB5\x8B\xE8\xAF\x95\xE6\x88\x98\xE5\xA3\xAB";
    // 剑圣1 (7 UTF-8 bytes)
    const char jianSheng1[] = "\xE5\x89\x91\xE5\x9C\xA3" "1";
    // 五字中文名 (15 UTF-8 bytes == NAME_LENGTH - 1)
    const char fiveCjk[] = "\xE4\xBA\x94\xE5\xAD\x97\xE4\xB8\xAD\xE6\x96\x87\xE5\x90\x8D";

    EXPECT_TRUE(wydm::IsValidCharacterName(longZhanShen));
    EXPECT_TRUE(wydm::IsValidCharacterName(ceShiZhanShi));
    EXPECT_TRUE(wydm::IsValidCharacterName(jianSheng1));
    EXPECT_TRUE(wydm::IsValidCharacterName(fiveCjk));
    EXPECT_TRUE(wydm::IsValidCharacterName("War123"));
    EXPECT_TRUE(wydm::IsValidCharacterName("Hero-01"));
}

TEST_CASE(Utf8NameValidationRejectsInvalidUtf8ControlAndReserved) {
    // Too short (< 4 bytes: 1 CJK char = 3 bytes, or 3 ASCII chars)
    EXPECT_FALSE(wydm::IsValidCharacterName("\xE9\xBE\x99"));
    EXPECT_FALSE(wydm::IsValidCharacterName("abc"));

    // Too long (>= 16 bytes: 6 CJK chars = 18 bytes)
    const char sixCjk[] = "\xE4\xB8\x80\xE4\xBA\x8C\xE4\xB8\x89\xE5\x9B\x9B\xE4\xBA\x94\xE5\x85\xAD";
    EXPECT_FALSE(wydm::IsValidCharacterName(sixCjk));

    // Truncated / malformed UTF-8 sequences
    EXPECT_FALSE(wydm::IsValidCharacterName("\xE9\xBE\x99\xE6\x88"));
    EXPECT_FALSE(wydm::IsValidCharacterName("\x80\x80\x80\x80"));
    EXPECT_FALSE(wydm::IsValidCharacterName("\xED\xA0\x80\x61")); // UTF-16 surrogate
    EXPECT_FALSE(wydm::IsValidCharacterName("\xE0\x80\xAF\x61")); // overlong

    // Control characters, SQL injection punctuation, spaces, fullwidth space U+3000
    EXPECT_FALSE(wydm::IsValidCharacterName("ab'cd"));
    EXPECT_FALSE(wydm::IsValidCharacterName("ab cd"));
    EXPECT_FALSE(wydm::IsValidCharacterName("ab\ncd"));
    EXPECT_FALSE(wydm::IsValidCharacterName("\xE3\x80\x80\xE9\xBE\x99"));

    // Reserved command names
    EXPECT_FALSE(wydm::IsValidCharacterName("Reino"));
    EXPECT_FALSE(wydm::IsValidCharacterName("king"));
    EXPECT_FALSE(wydm::IsValidCharacterName("gritar"));
}

TEST_CASE(Utf8SafeTruncatePreservesFull15ByteCjkAndAvoidsSlicing) {
    // Exact 15-byte CJK string must survive untouched at maxBytes=15
    char exact15[16] = "\xE4\xBA\x94\xE5\xAD\x97\xE4\xB8\xAD\xE6\x96\x87\xE5\x90\x8D";
    wydm::Utf8SafeTruncateInPlace(exact15, 15);
    EXPECT_EQ(std::strlen(exact15), static_cast<size_t>(15));

    // Truncating 12-byte CJK string to maxBytes=10 must stop cleanly at 9 bytes (3 full CJK chars)
    char slice10[16] = "\xE6\xB5\x8B\xE8\xAF\x95\xE6\x88\x98\xE5\xA3\xAB";
    wydm::Utf8SafeTruncateInPlace(slice10, 10);
    EXPECT_EQ(std::strlen(slice10), static_cast<size_t>(9));
    EXPECT_TRUE(wydm::IsValidCharacterName(slice10));
}
