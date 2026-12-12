#include "pch.h"
#include "WydMZhLocalizer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

struct FmtRule
{
	std::vector<std::string> literals; // N+1 literal chunks around N placeholders
	std::vector<int> argOrder;         // placeholder index for each slot
	std::string zhTemplate;
	size_t fixedLen = 0;
};

bool g_loaded = false;
std::unordered_map<std::string, std::string> g_namesExact;
std::unordered_map<std::string, std::string> g_namesLower;
std::unordered_map<std::string, std::string> g_subsExact;
std::unordered_map<std::string, std::string> g_subsLower;
std::unordered_map<std::string, std::string> g_msgsExact;
std::unordered_map<std::string, std::string> g_msgsLower;
std::vector<FmtRule> g_fmtRules;

// Windows-1252 high bytes 0x80..0x9F mapped to Unicode code points.
static const unsigned short kWin1252High[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

bool IsValidUtf8String(const char* s, size_t len)
{
	const unsigned char* u = reinterpret_cast<const unsigned char*>(s);
	size_t i = 0;
	while (i < len)
	{
		unsigned char b0 = u[i];
		if (b0 <= 0x7Fu)
		{
			i += 1;
		}
		else if (b0 >= 0xC2u && b0 <= 0xDFu)
		{
			if (i + 2 > len || (u[i + 1] & 0xC0u) != 0x80u)
				return false;
			i += 2;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu)
		{
			if (i + 3 > len || (u[i + 1] & 0xC0u) != 0x80u || (u[i + 2] & 0xC0u) != 0x80u)
				return false;
			if ((b0 == 0xE0u && u[i + 1] < 0xA0u) || (b0 == 0xEDu && u[i + 1] >= 0xA0u))
				return false;
			i += 3;
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u)
		{
			if (i + 4 > len || (u[i + 1] & 0xC0u) != 0x80u || (u[i + 2] & 0xC0u) != 0x80u || (u[i + 3] & 0xC0u) != 0x80u)
				return false;
			if ((b0 == 0xF0u && u[i + 1] < 0x90u) || (b0 == 0xF4u && u[i + 1] > 0x8Fu))
				return false;
			i += 4;
		}
		else
		{
			return false;
		}
	}
	return true;
}

void AppendUtf8Codepoint(std::string& out, unsigned int cp)
{
	if (cp <= 0x7Fu)
	{
		out.push_back(static_cast<char>(cp));
	}
	else if (cp <= 0x7FFu)
	{
		out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	}
	else if (cp <= 0xFFFFu)
	{
		out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	}
	else
	{
		out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	}
}

std::string NormalizeToUtf8(const char* raw)
{
	if (!raw || !*raw)
		return std::string();

	const size_t len = std::strlen(raw);
	if (IsValidUtf8String(raw, len))
		return std::string(raw, len);

	std::string out;
	out.reserve(len + 16);
	const unsigned char* u = reinterpret_cast<const unsigned char*>(raw);
	for (size_t i = 0; i < len; ++i)
	{
		unsigned char b = u[i];
		if (b < 0x80u)
		{
			out.push_back(static_cast<char>(b));
		}
		else if (b >= 0x80u && b <= 0x9Fu)
		{
			AppendUtf8Codepoint(out, kWin1252High[b - 0x80u]);
		}
		else
		{
			AppendUtf8Codepoint(out, static_cast<unsigned int>(b));
		}
	}
	return out;
}

std::string ToLowerAscii(const std::string& s)
{
	std::string out = s;
	for (char& ch : out)
	{
		if (ch >= 'A' && ch <= 'Z')
			ch = static_cast<char>(ch - 'A' + 'a');
	}
	return out;
}

std::string TrimWhitespace(const std::string& s)
{
	size_t start = 0;
	while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n'))
		++start;
	size_t end = s.size();
	while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n'))
		--end;
	return s.substr(start, end - start);
}

std::string NormalizeEntityKey(const std::string& s)
{
	std::string t = TrimWhitespace(s);
	while (!t.empty() && (t.back() == '_' || t.back() == '@' || t.back() == ' '))
		t.pop_back();
	std::string out;
	out.reserve(t.size());
	bool prevSpace = false;
	for (char ch : t)
	{
		char mapped = (ch == '_') ? ' ' : ch;
		if (mapped == ' ')
		{
			if (!prevSpace && !out.empty())
				out.push_back(' ');
			prevSpace = true;
		}
		else
		{
			out.push_back(mapped);
			prevSpace = false;
		}
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

std::string ReplaceUnderscoreWithSpace(const std::string& s)
{
	std::string out = s;
	for (char& ch : out)
	{
		if (ch == '_')
			ch = ' ';
	}
	return out;
}

bool ParseFmtRule(const std::string& pattern, const std::string& zhTemplate, FmtRule& rule)
{
	rule.literals.clear();
	rule.argOrder.clear();
	rule.zhTemplate = zhTemplate;
	rule.fixedLen = 0;

	std::string current;
	size_t i = 0;
	while (i < pattern.size())
	{
		if (pattern[i] == '{')
		{
			if (i + 1 < pattern.size() && pattern[i + 1] == '{')
			{
				current.push_back('{');
				i += 2;
				continue;
			}
			size_t close = pattern.find('}', i + 1);
			if (close != std::string::npos && close > i + 1)
			{
				bool allDigits = true;
				int idx = 0;
				for (size_t k = i + 1; k < close; ++k)
				{
					if (pattern[k] < '0' || pattern[k] > '9')
					{
						allDigits = false;
						break;
					}
					idx = idx * 10 + (pattern[k] - '0');
				}
				if (allDigits && idx >= 0 && idx < 8)
				{
					rule.fixedLen += current.size();
					rule.literals.push_back(current);
					current.clear();
					rule.argOrder.push_back(idx);
					i = close + 1;
					continue;
				}
			}
		}
		else if (pattern[i] == '}' && i + 1 < pattern.size() && pattern[i + 1] == '}')
		{
			current.push_back('}');
			i += 2;
			continue;
		}
		current.push_back(pattern[i]);
		++i;
	}
	rule.fixedLen += current.size();
	rule.literals.push_back(current);
	return !rule.argOrder.empty();
}

void CopyToOut(const std::string& src, char* outBuf, size_t outSize)
{
	if (!outBuf || outSize == 0)
		return;
	if (src.size() < outSize)
	{
		std::memcpy(outBuf, src.data(), src.size());
		outBuf[src.size()] = '\0';
		return;
	}
	// UTF-8 safe truncation to outSize - 1 bytes
	size_t pos = 0;
	const size_t limit = outSize - 1;
	const unsigned char* u = reinterpret_cast<const unsigned char*>(src.data());
	while (pos < src.size())
	{
		size_t step = 1;
		unsigned char b0 = u[pos];
		if (b0 >= 0xC2u && b0 <= 0xDFu)
			step = 2;
		else if (b0 >= 0xE0u && b0 <= 0xEFu)
			step = 3;
		else if (b0 >= 0xF0u && b0 <= 0xF4u)
			step = 4;
		if (pos + step > limit)
			break;
		pos += step;
	}
	std::memcpy(outBuf, src.data(), pos);
	outBuf[pos] = '\0';
}

bool LookupNameInternal(const std::string& key, std::string& out)
{
	auto it = g_namesExact.find(key);
	if (it != g_namesExact.end())
	{
		out = it->second;
		return true;
	}
	std::string trimmed = TrimWhitespace(key);
	if (trimmed != key)
	{
		it = g_namesExact.find(trimmed);
		if (it != g_namesExact.end())
		{
			out = it->second;
			return true;
		}
	}
	std::string norm = NormalizeEntityKey(trimmed);
	if (!norm.empty())
	{
		it = g_namesExact.find(norm);
		if (it != g_namesExact.end())
		{
			out = it->second;
			return true;
		}
		auto itL = g_namesLower.find(ToLowerAscii(norm));
		if (itL != g_namesLower.end())
		{
			out = itL->second;
			return true;
		}
	}
	auto itL = g_namesLower.find(ToLowerAscii(trimmed));
	if (itL != g_namesLower.end())
	{
		out = itL->second;
		return true;
	}
	return false;
}

bool LookupSubtitleInternal(const std::string& key, std::string& out)
{
	auto it = g_subsExact.find(key);
	if (it != g_subsExact.end())
	{
		out = it->second;
		return true;
	}
	std::string trimmed = TrimWhitespace(key);
	if (trimmed.empty())
		return false;
	it = g_subsExact.find(trimmed);
	if (it != g_subsExact.end())
	{
		out = it->second;
		return true;
	}
	std::string noLead = trimmed;
	if (!noLead.empty() && noLead[0] == '_')
		noLead = TrimWhitespace(noLead.substr(1));
	it = g_subsExact.find(noLead);
	if (it != g_subsExact.end())
	{
		out = it->second;
		return true;
	}
	auto itL = g_subsLower.find(ToLowerAscii(noLead));
	if (itL != g_subsLower.end())
	{
		out = itL->second;
		return true;
	}
	std::string spaced = ReplaceUnderscoreWithSpace(noLead);
	itL = g_subsLower.find(ToLowerAscii(spaced));
	if (itL != g_subsLower.end())
	{
		out = itL->second;
		return true;
	}
	if (trimmed.size() >= 3 && trimmed.front() == '[' && trimmed.back() == ']')
	{
		std::string inner = trimmed.substr(1, trimmed.size() - 2);
		std::string innerZh;
		if (LookupSubtitleInternal(inner, innerZh))
		{
			out = "[" + innerZh + "]";
			return true;
		}
	}
	return false;
}

bool MatchFmtRule(const FmtRule& rule, const std::string& input, std::string args[8])
{
	const size_t numSlots = rule.argOrder.size();
	if (rule.literals.size() != numSlots + 1)
		return false;

	const std::string& prefix = rule.literals[0];
	if (input.size() < rule.fixedLen)
		return false;
	if (!prefix.empty() && input.compare(0, prefix.size(), prefix) != 0)
		return false;

	const std::string& suffix = rule.literals[numSlots];
	if (!suffix.empty())
	{
		if (input.size() < suffix.size())
			return false;
		if (input.compare(input.size() - suffix.size(), suffix.size(), suffix) != 0)
			return false;
	}

	size_t cursor = prefix.size();
	const size_t limit = input.size() - suffix.size();
	for (size_t s = 0; s < numSlots; ++s)
	{
		const std::string& nextLit = rule.literals[s + 1];
		size_t argEnd = limit;
		if (s + 1 < numSlots)
		{
			if (nextLit.empty())
				return false;
			size_t found = input.find(nextLit, cursor);
			if (found == std::string::npos || found > limit)
				return false;
			argEnd = found;
		}
		if (argEnd < cursor)
			return false;
		const int argIdx = rule.argOrder[s];
		if (argIdx >= 0 && argIdx < 8)
			args[argIdx] = input.substr(cursor, argEnd - cursor);
		cursor = argEnd + (s + 1 < numSlots ? nextLit.size() : 0);
	}
	return true;
}

std::string RenderFmtTemplate(const std::string& tmpl, const std::string args[8])
{
	std::string out;
	out.reserve(tmpl.size() + 32);
	size_t i = 0;
	while (i < tmpl.size())
	{
		if (tmpl[i] == '{')
		{
			if (i + 1 < tmpl.size() && tmpl[i + 1] == '{')
			{
				out.push_back('{');
				i += 2;
				continue;
			}
			size_t close = tmpl.find('}', i + 1);
			if (close != std::string::npos && close > i + 1)
			{
				bool allDigits = true;
				int idx = 0;
				for (size_t k = i + 1; k < close; ++k)
				{
					if (tmpl[k] < '0' || tmpl[k] > '9')
					{
						allDigits = false;
						break;
					}
					idx = idx * 10 + (tmpl[k] - '0');
				}
				if (allDigits && idx >= 0 && idx < 8)
				{
					std::string val = TrimWhitespace(args[idx]);
					// Preserve raw command token after "/tab " so user can actually type the command.
					const bool afterTabCmd = out.size() >= 5 && out.compare(out.size() - 5, 5, "/tab ") == 0;
					if (!afterTabCmd && !val.empty())
					{
						std::string zhArg;
						if (LookupSubtitleInternal(val, zhArg))
							val = zhArg;
						else if (LookupNameInternal(val, zhArg))
							val = zhArg;
					}
					out.append(val);
					i = close + 1;
					continue;
				}
			}
		}
		else if (tmpl[i] == '}' && i + 1 < tmpl.size() && tmpl[i + 1] == '}')
		{
			out.push_back('}');
			i += 2;
			continue;
		}
		out.push_back(tmpl[i]);
		++i;
	}
	return out;
}

bool TryTranslateMessageCore(const std::string& text, std::string& out)
{
	std::string trimmed = TrimWhitespace(text);
	if (trimmed.empty())
		return false;

	auto it = g_msgsExact.find(trimmed);
	if (it != g_msgsExact.end())
	{
		out = it->second;
		return true;
	}

	std::string spaced = ReplaceUnderscoreWithSpace(trimmed);
	if (spaced != trimmed)
	{
		it = g_msgsExact.find(spaced);
		if (it != g_msgsExact.end())
		{
			out = it->second;
			return true;
		}
	}

	auto itL = g_msgsLower.find(ToLowerAscii(trimmed));
	if (itL != g_msgsLower.end())
	{
		out = itL->second;
		return true;
	}

	for (const FmtRule& rule : g_fmtRules)
	{
		std::string args[8];
		if (MatchFmtRule(rule, trimmed, args))
		{
			out = RenderFmtTemplate(rule.zhTemplate, args);
			return true;
		}
	}
	return false;
}

} // namespace

void WydZhLocalizerInit()
{
	if (g_loaded)
		return;
	g_loaded = true;

	static const char* kCandidatePaths[] = {
		"/UI/zh_cn_runtime.tsv",
		"UI/zh_cn_runtime.tsv",
		"UI\\zh_cn_runtime.tsv",
	};

	FILE* fp = nullptr;
	for (const char* path : kCandidatePaths)
	{
		fp = std::fopen(path, "rb");
		if (fp)
			break;
	}
	if (!fp)
		return;

	char lineBuf[2048];
	while (std::fgets(lineBuf, sizeof(lineBuf), fp))
	{
		size_t len = std::strlen(lineBuf);
		while (len > 0 && (lineBuf[len - 1] == '\n' || lineBuf[len - 1] == '\r'))
			lineBuf[--len] = '\0';
		if (len == 0 || lineBuf[0] == '#')
			continue;

		char* tab1 = std::strchr(lineBuf, '\t');
		if (!tab1)
			continue;
		char* tab2 = std::strchr(tab1 + 1, '\t');
		if (!tab2)
			continue;

		*tab1 = '\0';
		*tab2 = '\0';
		const char* kind = lineBuf;
		std::string key(tab1 + 1);
		std::string val(tab2 + 1);
		if (key.empty() || val.empty())
			continue;

		if (std::strcmp(kind, "NAME") == 0)
		{
			g_namesExact[key] = val;
			g_namesLower[ToLowerAscii(key)] = val;
			std::string norm = NormalizeEntityKey(key);
			if (!norm.empty())
			{
				g_namesExact.emplace(norm, val);
				g_namesLower.emplace(ToLowerAscii(norm), val);
			}
		}
		else if (std::strcmp(kind, "SUB") == 0)
		{
			g_subsExact[key] = val;
			g_subsLower[ToLowerAscii(key)] = val;
		}
		else if (std::strcmp(kind, "MSG") == 0)
		{
			g_msgsExact[key] = val;
			g_msgsLower[ToLowerAscii(key)] = val;
		}
		else if (std::strcmp(kind, "FMT") == 0)
		{
			FmtRule rule;
			if (ParseFmtRule(key, val, rule))
				g_fmtRules.push_back(std::move(rule));
		}
	}

	std::fclose(fp);

	// Prefer more specific FMT rules (more fixed literal bytes) before shorter ones.
	std::stable_sort(g_fmtRules.begin(), g_fmtRules.end(), [](const FmtRule& a, const FmtRule& b) {
		return a.fixedLen > b.fixedLen;
	});
}

int WydUtf8VisualColumns(const char* text)
{
	if (!text || !*text)
		return 0;

	const unsigned char* u = reinterpret_cast<const unsigned char*>(text);
	int cols = 0;
	size_t i = 0;
	while (u[i] != 0)
	{
		unsigned char b0 = u[i];
		if (b0 <= 0x7Fu)
		{
			cols += 1;
			i += 1;
		}
		else if (b0 >= 0xC2u && b0 <= 0xDFu && u[i + 1] != 0 && (u[i + 1] & 0xC0u) == 0x80u)
		{
			cols += 1;
			i += 2;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu && u[i + 1] != 0 && u[i + 2] != 0 &&
				 (u[i + 1] & 0xC0u) == 0x80u && (u[i + 2] & 0xC0u) == 0x80u)
		{
			cols += 2;
			i += 3;
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u && u[i + 1] != 0 && u[i + 2] != 0 && u[i + 3] != 0 &&
				 (u[i + 1] & 0xC0u) == 0x80u && (u[i + 2] & 0xC0u) == 0x80u && (u[i + 3] & 0xC0u) == 0x80u)
		{
			cols += 2;
			i += 4;
		}
		else
		{
			cols += 1;
			i += 1;
		}
	}
	return cols;
}

bool WydUtf8SplitAtColumns(const char* text, int maxCols, char* line1, size_t cap1, char* line2, size_t cap2)
{
	if (line1 && cap1 > 0)
		line1[0] = '\0';
	if (line2 && cap2 > 0)
		line2[0] = '\0';
	if (!text || !*text)
		return false;

	const unsigned char* u = reinterpret_cast<const unsigned char*>(text);
	size_t i = 0;
	int cols = 0;
	size_t splitByte = 0;
	bool needSplit = false;

	while (u[i] != 0)
	{
		size_t step = 1;
		int charCols = 1;
		unsigned char b0 = u[i];
		if (b0 <= 0x7Fu)
		{
			step = 1;
			charCols = 1;
		}
		else if (b0 >= 0xC2u && b0 <= 0xDFu && u[i + 1] != 0 && (u[i + 1] & 0xC0u) == 0x80u)
		{
			step = 2;
			charCols = 1;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu && u[i + 1] != 0 && u[i + 2] != 0 &&
				 (u[i + 1] & 0xC0u) == 0x80u && (u[i + 2] & 0xC0u) == 0x80u)
		{
			step = 3;
			charCols = 2;
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u && u[i + 1] != 0 && u[i + 2] != 0 && u[i + 3] != 0 &&
				 (u[i + 1] & 0xC0u) == 0x80u && (u[i + 2] & 0xC0u) == 0x80u && (u[i + 3] & 0xC0u) == 0x80u)
		{
			step = 4;
			charCols = 2;
		}

		if (cols + charCols > maxCols && i > 0)
		{
			splitByte = i;
			needSplit = true;
			break;
		}
		cols += charCols;
		i += step;
	}

	if (!needSplit)
	{
		CopyToOut(std::string(text), line1, cap1);
		return false;
	}

	CopyToOut(std::string(text, splitByte), line1, cap1);
	CopyToOut(std::string(text + splitByte), line2, cap2);
	return line2 && line2[0] != '\0';
}

const char* WydZhTranslateEntityName(const char* rawName, char* outBuf, size_t outSize)
{
	if (!rawName || !*rawName)
	{
		if (outBuf && outSize > 0)
			outBuf[0] = '\0';
		return outBuf ? outBuf : "";
	}
	WydZhLocalizerInit();

	std::string utf8 = NormalizeToUtf8(rawName);
	std::string translated;
	if (LookupNameInternal(utf8, translated))
	{
		CopyToOut(translated, outBuf, outSize);
		return outBuf ? outBuf : rawName;
	}
	CopyToOut(utf8, outBuf, outSize);
	return outBuf ? outBuf : rawName;
}

const char* WydZhTranslateSubtitle(const char* rawNick, char* outBuf, size_t outSize)
{
	if (!rawNick || !*rawNick)
	{
		if (outBuf && outSize > 0)
			outBuf[0] = '\0';
		return outBuf ? outBuf : "";
	}
	WydZhLocalizerInit();

	std::string utf8 = NormalizeToUtf8(rawNick);
	std::string translated;
	if (LookupSubtitleInternal(utf8, translated))
	{
		CopyToOut(translated, outBuf, outSize);
		return outBuf ? outBuf : rawNick;
	}
	CopyToOut(utf8, outBuf, outSize);
	return outBuf ? outBuf : rawNick;
}

const char* WydZhTranslateMessage(const char* rawMsg, char* outBuf, size_t outSize)
{
	if (!rawMsg || !*rawMsg)
	{
		if (outBuf && outSize > 0)
			outBuf[0] = '\0';
		return outBuf ? outBuf : "";
	}
	WydZhLocalizerInit();

	std::string utf8 = NormalizeToUtf8(rawMsg);
	std::string translated;
	if (TryTranslateMessageCore(utf8, translated))
	{
		CopyToOut(translated, outBuf, outSize);
		return outBuf ? outBuf : rawMsg;
	}

	// Preserve leading chat/notice prefix (!, ^, @, #) if the body matches a rule.
	if (utf8.size() >= 2)
	{
		char p0 = utf8[0];
		if ((p0 == '!' || p0 == '^' || p0 == '@' || p0 == '#') &&
			!(p0 == '!' && (utf8[1] == '#' || utf8[1] == '!')))
		{
			std::string body = utf8.substr(1);
			if (TryTranslateMessageCore(body, translated))
			{
				std::string combined;
				combined.push_back(p0);
				combined.append(translated);
				CopyToOut(combined, outBuf, outSize);
				return outBuf ? outBuf : rawMsg;
			}
		}
	}

	CopyToOut(utf8, outBuf, outSize);
	return outBuf ? outBuf : rawMsg;
}
