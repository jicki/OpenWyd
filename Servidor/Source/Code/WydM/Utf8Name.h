#pragma once

#include <cstddef>
#include <cstring>

namespace wydm
{

// Truncate a fixed-size C buffer in-place to at most maxBytes bytes without
// splitting a multi-byte UTF-8 sequence, always writing a trailing NUL byte.
inline void Utf8SafeTruncateInPlace(char* buf, size_t maxBytes)
{
	if (!buf)
		return;
	buf[maxBytes] = '\0';

	const size_t len = std::strlen(buf);
	if (len == 0)
		return;

	const unsigned char* u = reinterpret_cast<const unsigned char*>(buf);
	size_t i = 0;
	size_t lastGood = 0;
	while (i < len)
	{
		unsigned char b0 = u[i];
		size_t step = 0;
		if (b0 <= 0x7Fu)
		{
			step = 1;
		}
		else if (b0 >= 0xC2u && b0 <= 0xDFu)
		{
			if (i + 2 <= len && (u[i + 1] & 0xC0u) == 0x80u)
				step = 2;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu)
		{
			if (i + 3 <= len &&
				(u[i + 1] & 0xC0u) == 0x80u &&
				(u[i + 2] & 0xC0u) == 0x80u &&
				!(b0 == 0xE0u && u[i + 1] < 0xA0u) &&
				!(b0 == 0xEDu && u[i + 1] >= 0xA0u))
			{
				step = 3;
			}
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u)
		{
			if (i + 4 <= len &&
				(u[i + 1] & 0xC0u) == 0x80u &&
				(u[i + 2] & 0xC0u) == 0x80u &&
				(u[i + 3] & 0xC0u) == 0x80u &&
				!(b0 == 0xF0u && u[i + 1] < 0x90u) &&
				!(b0 == 0xF4u && u[i + 1] > 0x8Fu))
			{
				step = 4;
			}
		}

		if (step == 0)
		{
			// Legacy CP-1252 / non-UTF-8 byte: preserve if strictly before maxBytes,
			// stop only when an incomplete UTF-8 lead byte hits the end of the buffer.
			if (i + 1 >= maxBytes && b0 >= 0xC0u)
				break;
			step = 1;
		}
		if (i + step > maxBytes)
			break;
		i += step;
		lastGood = i;
	}
	buf[lastGood] = '\0';
}

// Strict UTF-8 character name validator used by BASE_CheckValidString.
// Accepts ASCII [a-zA-Z0-9-] and valid multi-byte UTF-8 Unicode/CJK letters,
// length 4..15 bytes (e.g. >= 4 ASCII chars or >= 2 CJK chars = 6 bytes, up to 5 CJK chars = 15 bytes).
inline bool IsValidCharacterName(const char* name, size_t maxFieldBytes = 16)
{
	if (!name)
		return false;

	const size_t len = std::strlen(name);
	if (len < 4 || len >= maxFieldBytes)
		return false;

	static const char* kReserved[] = {
		"Reino", "subcreate", "create", "gritar", "king", "kingdom",
		"getout", "gfame", "expulsar", "summonguild", "summon", "time",
		"relo", "stopally", "stopwar",
	};
	for (const char* r : kReserved)
	{
		if (std::strcmp(name, r) == 0)
			return false;
	}

	const unsigned char* u = reinterpret_cast<const unsigned char*>(name);
	size_t j = 0;
	while (j < len)
	{
		unsigned char b0 = u[j];
		if (b0 <= 0x7Fu)
		{
			const bool isAlpha = (b0 >= 'a' && b0 <= 'z') || (b0 >= 'A' && b0 <= 'Z');
			const bool isDigit = (b0 >= '0' && b0 <= '9');
			if (isAlpha || isDigit || b0 == '-')
			{
				++j;
				continue;
			}
			return false;
		}
		if (b0 >= 0xC2u && b0 <= 0xDFu)
		{
			if (j + 2 > len || (u[j + 1] & 0xC0u) != 0x80u)
				return false;
			unsigned int cp = ((b0 & 0x1Fu) << 6) | (u[j + 1] & 0x3Fu);
			// Reject C1 control characters U+0080..U+009F and NBSP U+00A0
			if (cp <= 0x00A0u)
				return false;
			j += 2;
			continue;
		}
		if (b0 >= 0xE0u && b0 <= 0xEFu)
		{
			if (j + 3 > len || (u[j + 1] & 0xC0u) != 0x80u || (u[j + 2] & 0xC0u) != 0x80u)
				return false;
			if ((b0 == 0xE0u && u[j + 1] < 0xA0u) || (b0 == 0xEDu && u[j + 1] >= 0xA0u))
				return false;
			unsigned int cp = ((b0 & 0x0Fu) << 12) | ((u[j + 1] & 0x3Fu) << 6) | (u[j + 2] & 0x3Fu);
			// Reject zero-width/bidi controls, fullwidth space U+3000, BOM U+FEFF, replacement U+FFFD
			if (cp == 0x3000u || cp == 0xFEFFu || cp == 0xFFFDu || (cp >= 0x2000u && cp <= 0x206Fu))
				return false;
			j += 3;
			continue;
		}
		if (b0 >= 0xF0u && b0 <= 0xF4u)
		{
			if (j + 4 > len || (u[j + 1] & 0xC0u) != 0x80u ||
				(u[j + 2] & 0xC0u) != 0x80u || (u[j + 3] & 0xC0u) != 0x80u)
				return false;
			if ((b0 == 0xF0u && u[j + 1] < 0x90u) || (b0 == 0xF4u && u[j + 1] > 0x8Fu))
				return false;
			j += 4;
			continue;
		}
		return false;
	}

	return true;
}

} // namespace wydm
