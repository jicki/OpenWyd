#pragma once

#include "WydM/SidecarClient.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace wydm {

constexpr uint16_t kMaxSeasonConfigTier = 60;
constexpr int kMaxSeasonItemId = 6500;          // Matches MAX_ITEMLIST in Basedef.h
constexpr int32_t kMaxSeasonRewardItemCount = 120; // Matches WYD stack cap (unsigned char cValue)
constexpr int64_t kMaxSeasonRewardGold = 2000000000; // Matches MAX_COIN in Basedef.h

enum class SeasonMissionType : uint8_t {
    MobKill = 0,
    BossKill = 1,
    DungeonClear = 2,
    PvpKill = 3,
    EnhanceAttempt = 4,
    Count = 5,
};

constexpr size_t kSeasonMissionTypeCount = static_cast<size_t>(SeasonMissionType::Count);

struct SeasonMissionRule {
    int32_t pointsPerEvent = 0;
    int32_t dailyCap = 0;
};

struct SeasonRewardSpec {
    int64_t gold = 0;
    short itemIndex = 0;
    int32_t itemCount = 0;
};

struct SeasonTierRewards {
    SeasonRewardSpec free{};
    SeasonRewardSpec premium{};
};

struct SeasonConfig {
    int version = 1;
    uint32_t seasonId = 1;
    std::string name;
    int64_t pointsPerTier = 100;
    uint16_t maxTier = 60;
    int32_t weeklyPointsCap = 0; // 0 = unlimited; >0 = weekly point ceiling
    std::array<SeasonMissionRule, kSeasonMissionTypeCount> missions{};
    std::array<SeasonTierRewards, kMaxSeasonConfigTier> tiers{};

    static SeasonConfig Defaults();
    static std::optional<SeasonConfig> LoadFromJsonString(const std::string& jsonText);
    static std::optional<SeasonConfig> LoadFromJsonFile(const std::string& path);
    static SeasonConfig LoadOrDefault(const std::string& path);
    static std::optional<SeasonMissionType> ParseMissionType(const std::string& key) noexcept;

    bool IsValid() const noexcept;
    const SeasonMissionRule* MissionRule(SeasonMissionType type) const noexcept;
    const SeasonRewardSpec* RewardFor(uint16_t tier, bool premiumTrack) const noexcept;
    bool ApplySidecarOverlay(const ActiveSeasonPayload& payload);
};

const SeasonConfig& ActiveSeasonConfig() noexcept;
void SetActiveSeasonConfig(SeasonConfig config);
void ResetActiveSeasonConfig();

} // namespace wydm
