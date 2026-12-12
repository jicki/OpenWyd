#pragma once

#include <cstddef>

// Preload /UI/zh_cn_runtime.tsv once (safe to call multiple times; also lazily loaded on first query).
void WydZhLocalizerInit();

// Count visual display columns of a UTF-8 string (ASCII = 1, multi-byte CJK/fullwidth = 2).
int WydUtf8VisualColumns(const char* text);

// Split a UTF-8 string into two lines without slicing multi-byte characters.
// Returns true if split into two non-empty lines, false if everything fits in line1.
bool WydUtf8SplitAtColumns(const char* text, int maxCols, char* line1, size_t cap1, char* line2, size_t cap2);

// Translate NPC / Monster names (returns outBuf; preserves custom player names untouched).
const char* WydZhTranslateEntityName(const char* rawName, char* outBuf, size_t outSize);

// Translate NPC overhead subtitles (_Loja Consumiveis, etc.) and player titles (NOVATO, etc.).
const char* WydZhTranslateSubtitle(const char* rawNick, char* outBuf, size_t outSize);

// Translate server notices, NPC dialogues, and dynamic formatted messages.
const char* WydZhTranslateMessage(const char* rawMsg, char* outBuf, size_t outSize);
