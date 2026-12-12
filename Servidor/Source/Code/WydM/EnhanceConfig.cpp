#include "WydM/EnhanceConfig.h"

#include "jsonlib/json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

namespace wydm {

namespace {

using json = nlohmann::json;

bool IsValidItemId(int64_t id) noexcept {
    return id > 0 && id < kMaxEnhanceItemId;
}

bool ExtractInt64(const json& obj, const char* key, int64_t& out) noexcept {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number_integer()) {
        return false;
    }
    if (it->is_number_unsigned()) {
        const uint64_t uval = it->get<uint64_t>();
        if (uval > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return false;
        }
        out = static_cast<int64_t>(uval);
        return true;
    }
    out = it->get<int64_t>();
    return true;
}

bool ExtractInt(const json& obj, const char* key, int& out) noexcept {
    int64_t v = 0;
    if (!ExtractInt64(obj, key, v)) {
        return false;
    }
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

bool ExtractFiniteDouble(const json& obj, const char* key, double& out) noexcept {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number()) {
        return false;
    }
    const double v = it->get<double>();
    if (!std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

bool ExtractItemIdList(const json& obj, const char* key, std::vector<short>& out) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_array() || it->empty()) {
        return false;
    }
    std::vector<short> parsed;
    parsed.reserve(it->size());
    for (const auto& elem : *it) {
        if (!elem.is_number_integer()) {
            return false;
        }
        int64_t id = 0;
        if (elem.is_number_unsigned()) {
            const uint64_t uval = elem.get<uint64_t>();
            if (uval >= static_cast<uint64_t>(kMaxEnhanceItemId)) {
                return false;
            }
            id = static_cast<int64_t>(uval);
        } else {
            id = elem.get<int64_t>();
        }
        if (!IsValidItemId(id)) {
            return false;
        }
        const short sid = static_cast<short>(id);
        if (std::find(parsed.begin(), parsed.end(), sid) == parsed.end()) {
            parsed.push_back(sid);
        }
    }
    out = std::move(parsed);
    return true;
}

EnhanceConfig& ActiveConfigStorage() noexcept {
    static EnhanceConfig instance = EnhanceConfig::Defaults();
    return instance;
}

} // namespace

EnhanceConfig EnhanceConfig::Defaults() {
    EnhanceConfig cfg{};
    cfg.version = 1;

    cfg.enhance.safeLevel = 5;
    cfg.enhance.breakStartLevel = 12;
    cfg.enhance.stoneItemId = 413;
    cfg.enhance.protectionItemIds = {3140};

    static constexpr double kBaselineRates[kEnhanceConfigLevelCount] = {
        1.00, 1.00, 1.00, 1.00, 1.00, 1.00, // +0..+5 safe
        0.75, 0.65, 0.55, 0.45, 0.35,       // +6..+10
        0.25, 0.18, 0.12, 0.08              // +11..+14
    };
    static constexpr int kBaselinePity[kEnhanceConfigLevelCount] = {
        1, 1, 1, 1, 1, 1, // +0..+5
        4, 4, 4, 4,       // +6..+9
        6, 6,             // +10..+11
        10, 10, 10        // +12..+14
    };

    for (int i = 0; i < kEnhanceConfigLevelCount; ++i) {
        cfg.enhance.levels[i].successRate = kBaselineRates[i];
        cfg.enhance.levels[i].pityMax = kBaselinePity[i];
        cfg.enhance.levels[i].goldCost = 50000;
        cfg.enhance.levels[i].materialCost = 1;
    }

    cfg.transfer.goldCost = 100000;
    cfg.transfer.materialCost = 1;
    cfg.transfer.minSourceEnhanceLevel = 0;
    cfg.transfer.allowedCatalystItemIds = {413, 3140};

    return cfg;
}

bool EnhanceConfig::IsValid() const noexcept {
    if (version < 1) {
        return false;
    }
    if (enhance.safeLevel < 0 || enhance.safeLevel > kEnhanceConfigLevelCount) {
        return false;
    }
    if (enhance.breakStartLevel < 0 || enhance.breakStartLevel > kEnhanceConfigLevelCount) {
        return false;
    }
    if (enhance.breakStartLevel < enhance.safeLevel) {
        return false;
    }
    if (!IsValidItemId(enhance.stoneItemId)) {
        return false;
    }
    if (enhance.protectionItemIds.empty()) {
        return false;
    }
    for (short id : enhance.protectionItemIds) {
        if (!IsValidItemId(id)) {
            return false;
        }
    }
    for (const auto& rule : enhance.levels) {
        if (!std::isfinite(rule.successRate) || rule.successRate < 0.0 || rule.successRate > 1.0) {
            return false;
        }
        if (rule.pityMax < 1) {
            return false;
        }
        if (rule.goldCost < 0 || rule.materialCost < 0) {
            return false;
        }
    }

    if (transfer.goldCost < 0 || transfer.materialCost < 0) {
        return false;
    }
    if (transfer.minSourceEnhanceLevel < 0 || transfer.minSourceEnhanceLevel > kEnhanceConfigLevelCount) {
        return false;
    }
    if (transfer.allowedCatalystItemIds.empty()) {
        return false;
    }
    for (short id : transfer.allowedCatalystItemIds) {
        if (!IsValidItemId(id)) {
            return false;
        }
    }

    return true;
}

std::optional<EnhanceConfig> EnhanceConfig::LoadFromJsonString(const std::string& jsonText) {
    if (jsonText.empty()) {
        return std::nullopt;
    }

    const json root = json::parse(jsonText, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded() || !root.is_object() || root.empty()) {
        return std::nullopt;
    }

    EnhanceConfig cfg{};
    if (root.contains("version")) {
        if (!ExtractInt(root, "version", cfg.version) || cfg.version < 1) {
            return std::nullopt;
        }
    } else {
        cfg.version = 1;
    }

    const auto enhIt = root.find("enhance");
    const auto txIt = root.find("transfer");
    if (enhIt == root.end() || !enhIt->is_object() ||
        txIt == root.end() || !txIt->is_object()) {
        return std::nullopt;
    }

    const json& enh = *enhIt;
    if (!ExtractInt(enh, "safeLevel", cfg.enhance.safeLevel) ||
        !ExtractInt(enh, "breakStartLevel", cfg.enhance.breakStartLevel)) {
        return std::nullopt;
    }

    int stoneId = 0;
    if (!ExtractInt(enh, "stoneItemId", stoneId) || !IsValidItemId(stoneId)) {
        return std::nullopt;
    }
    cfg.enhance.stoneItemId = static_cast<short>(stoneId);

    if (!ExtractItemIdList(enh, "protectionItemIds", cfg.enhance.protectionItemIds)) {
        return std::nullopt;
    }

    const auto levelsIt = enh.find("levels");
    if (levelsIt == enh.end() || !levelsIt->is_array() ||
        levelsIt->size() != static_cast<size_t>(kEnhanceConfigLevelCount)) {
        return std::nullopt;
    }

    std::array<bool, kEnhanceConfigLevelCount> seenLevels{};
    for (const auto& entry : *levelsIt) {
        if (!entry.is_object()) {
            return std::nullopt;
        }
        int lvl = -1;
        if (!ExtractInt(entry, "level", lvl) ||
            lvl < 0 || lvl >= kEnhanceConfigLevelCount ||
            seenLevels[lvl]) {
            return std::nullopt;
        }
        seenLevels[lvl] = true;

        EnhanceLevelRule rule{};
        if (!ExtractFiniteDouble(entry, "successRate", rule.successRate) ||
            !ExtractInt(entry, "pityMax", rule.pityMax) ||
            !ExtractInt64(entry, "goldCost", rule.goldCost) ||
            !ExtractInt(entry, "materialCost", rule.materialCost)) {
            return std::nullopt;
        }
        cfg.enhance.levels[lvl] = rule;
    }

    const json& tx = *txIt;
    if (!ExtractInt64(tx, "goldCost", cfg.transfer.goldCost) ||
        !ExtractInt(tx, "materialCost", cfg.transfer.materialCost) ||
        !ExtractInt(tx, "minSourceEnhanceLevel", cfg.transfer.minSourceEnhanceLevel) ||
        !ExtractItemIdList(tx, "allowedCatalystItemIds", cfg.transfer.allowedCatalystItemIds)) {
        return std::nullopt;
    }

    if (!cfg.IsValid()) {
        return std::nullopt;
    }
    return cfg;
}

std::optional<EnhanceConfig> EnhanceConfig::LoadFromJsonFile(const std::string& path) {
    if (path.empty()) {
        return std::nullopt;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::nullopt;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) {
        return std::nullopt;
    }
    return LoadFromJsonString(oss.str());
}

EnhanceConfig EnhanceConfig::LoadOrDefault(const std::string& path) {
    if (auto parsed = LoadFromJsonFile(path)) {
        return *parsed;
    }
    return Defaults();
}

bool EnhanceConfig::IsAllowedProtectionItem(short itemIndex) const noexcept {
    if (itemIndex <= 0) {
        return false;
    }
    return std::find(enhance.protectionItemIds.begin(), enhance.protectionItemIds.end(), itemIndex) !=
           enhance.protectionItemIds.end();
}

bool EnhanceConfig::IsAllowedTransferCatalyst(short itemIndex) const noexcept {
    if (itemIndex <= 0) {
        return false;
    }
    return std::find(transfer.allowedCatalystItemIds.begin(), transfer.allowedCatalystItemIds.end(), itemIndex) !=
           transfer.allowedCatalystItemIds.end();
}

const EnhanceLevelRule* EnhanceConfig::LevelRule(int currentLevel) const noexcept {
    if (currentLevel < 0 || currentLevel >= kEnhanceConfigLevelCount) {
        return nullptr;
    }
    return &enhance.levels[currentLevel];
}

const EnhanceConfig& ActiveEnhanceConfig() noexcept {
    return ActiveConfigStorage();
}

void SetActiveEnhanceConfig(EnhanceConfig config) {
    if (config.IsValid()) {
        ActiveConfigStorage() = std::move(config);
    }
}

void ResetActiveEnhanceConfig() {
    ActiveConfigStorage() = EnhanceConfig::Defaults();
}

} // namespace wydm
