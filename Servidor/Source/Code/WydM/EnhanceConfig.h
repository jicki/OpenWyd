#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wydm {

constexpr int kEnhanceConfigLevelCount = 15; // Levels 0..14 (+0->+1 through +14->+15)
constexpr int kMaxEnhanceItemId = 6500;      // Matches MAX_ITEMLIST in Basedef.h

struct EnhanceLevelRule {
    double successRate = 0.0;
    int pityMax = 1;
    int64_t goldCost = 50000;
    int materialCost = 1;
};

struct EnhanceRulesConfig {
    int safeLevel = 5;
    int breakStartLevel = 12;
    short stoneItemId = 413;
    std::vector<short> protectionItemIds;
    std::array<EnhanceLevelRule, kEnhanceConfigLevelCount> levels{};
};

struct TransferRulesConfig {
    int64_t goldCost = 100000;
    int materialCost = 1;
    int minSourceEnhanceLevel = 0;
    std::vector<short> allowedCatalystItemIds;
};

struct EnhanceConfig {
    int version = 1;
    EnhanceRulesConfig enhance{};
    TransferRulesConfig transfer{};

    static EnhanceConfig Defaults();
    static std::optional<EnhanceConfig> LoadFromJsonString(const std::string& jsonText);
    static std::optional<EnhanceConfig> LoadFromJsonFile(const std::string& path);
    static EnhanceConfig LoadOrDefault(const std::string& path);

    bool IsValid() const noexcept;
    bool IsAllowedProtectionItem(short itemIndex) const noexcept;
    bool IsAllowedTransferCatalyst(short itemIndex) const noexcept;
    const EnhanceLevelRule* LevelRule(int currentLevel) const noexcept;
};

const EnhanceConfig& ActiveEnhanceConfig() noexcept;
void SetActiveEnhanceConfig(EnhanceConfig config);
void ResetActiveEnhanceConfig();

} // namespace wydm
