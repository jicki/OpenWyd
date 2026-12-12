#include "WydM/SeasonConfig.h"

#include "jsonlib/json.hpp"

#include <array>
#include <fstream>
#include <limits>
#include <sstream>

namespace wydm {

namespace {

using json = nlohmann::json;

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

bool ExtractInt32(const json& obj, const char* key, int32_t& out) noexcept {
    int64_t v = 0;
    if (!ExtractInt64(obj, key, v)) {
        return false;
    }
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) {
        return false;
    }
    out = static_cast<int32_t>(v);
    return true;
}

bool ExtractString(const json& obj, const char* key, std::string& out) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_string()) {
        return false;
    }
    out = it->get<std::string>();
    return true;
}

bool IsValidRewardSpec(const SeasonRewardSpec& spec) noexcept {
    if (spec.gold < 0 || spec.gold > kMaxSeasonRewardGold) {
        return false;
    }
    if (spec.itemIndex < 0 || spec.itemIndex >= kMaxSeasonItemId) {
        return false;
    }
    if (spec.itemCount < 0 || spec.itemCount > kMaxSeasonRewardItemCount) {
        return false;
    }
    if (spec.itemIndex > 0 && spec.itemCount < 1) {
        return false;
    }
    if (spec.itemIndex == 0 && spec.itemCount != 0) {
        return false;
    }
    return true;
}

bool ParseRewardSpec(const json& obj, SeasonRewardSpec& out) noexcept {
    if (!obj.is_object()) {
        return false;
    }
    int64_t gold = 0;
    int32_t itemIndex = 0;
    int32_t itemCount = 0;
    if (!ExtractInt64(obj, "gold", gold) ||
        !ExtractInt32(obj, "itemIndex", itemIndex) ||
        !ExtractInt32(obj, "itemCount", itemCount)) {
        return false;
    }
    if (itemIndex < 0 || itemIndex >= kMaxSeasonItemId) {
        return false;
    }
    SeasonRewardSpec spec{};
    spec.gold = gold;
    spec.itemIndex = static_cast<short>(itemIndex);
    spec.itemCount = itemCount;
    if (!IsValidRewardSpec(spec)) {
        return false;
    }
    out = spec;
    return true;
}

void FillBaselineTierGold(std::array<SeasonTierRewards, kMaxSeasonConfigTier>& tiers) noexcept {
    for (uint16_t tier = 1; tier <= kMaxSeasonConfigTier; ++tier) {
        const int64_t baseGold = static_cast<int64_t>(tier) * 50000;
        tiers[tier - 1].free = SeasonRewardSpec{baseGold, 0, 0};
        tiers[tier - 1].premium = SeasonRewardSpec{baseGold * 2, 0, 0};
    }
}

SeasonConfig& ActiveSeasonConfigStorage() noexcept {
    static SeasonConfig instance = SeasonConfig::Defaults();
    return instance;
}

} // namespace

std::optional<SeasonMissionType> SeasonConfig::ParseMissionType(const std::string& key) noexcept {
    if (key == "mob_kill") {
        return SeasonMissionType::MobKill;
    }
    if (key == "boss_kill") {
        return SeasonMissionType::BossKill;
    }
    if (key == "dungeon_clear") {
        return SeasonMissionType::DungeonClear;
    }
    if (key == "pvp_kill") {
        return SeasonMissionType::PvpKill;
    }
    if (key == "enhance_attempt") {
        return SeasonMissionType::EnhanceAttempt;
    }
    return std::nullopt;
}

SeasonConfig SeasonConfig::Defaults() {
    SeasonConfig cfg{};
    cfg.version = 1;
    cfg.seasonId = 1;
    // UTF-8: "第1赛季：觉醒" (hex-escaped because Servidor builds with -fexec-charset=WINDOWS-1252)
    cfg.name = "\xE7\xAC\xAC" "1\xE8\xB5\x9B\xE5\xAD\xA3\xEF\xBC\x9A\xE8\xA7\x89\xE9\x86\x92";
    cfg.pointsPerTier = 100;
    cfg.maxTier = 60;
    cfg.weeklyPointsCap = 2500;

    cfg.missions[static_cast<size_t>(SeasonMissionType::MobKill)] = {10, 200};
    cfg.missions[static_cast<size_t>(SeasonMissionType::BossKill)] = {50, 250};
    cfg.missions[static_cast<size_t>(SeasonMissionType::DungeonClear)] = {80, 240};
    cfg.missions[static_cast<size_t>(SeasonMissionType::PvpKill)] = {25, 150};
    cfg.missions[static_cast<size_t>(SeasonMissionType::EnhanceAttempt)] = {15, 90};

    FillBaselineTierGold(cfg.tiers);
    cfg.tiers[0].free = {50000, 412, 2};
    cfg.tiers[0].premium = {100000, 413, 1};
    cfg.tiers[4].free = {250000, 412, 5};
    cfg.tiers[4].premium = {500000, 413, 3};
    cfg.tiers[9].free = {500000, 413, 2};
    cfg.tiers[9].premium = {1000000, 3140, 1};
    cfg.tiers[14].free = {750000, 412, 10};
    cfg.tiers[14].premium = {1500000, 413, 5};
    cfg.tiers[19].free = {1000000, 413, 3};
    cfg.tiers[19].premium = {2000000, 3140, 2};
    cfg.tiers[24].free = {1250000, 412, 15};
    cfg.tiers[24].premium = {2500000, 413, 8};
    cfg.tiers[29].free = {1500000, 413, 5};
    cfg.tiers[29].premium = {3000000, 3140, 3};
    cfg.tiers[39].free = {2000000, 413, 8};
    cfg.tiers[39].premium = {4000000, 3140, 4};
    cfg.tiers[49].free = {2500000, 413, 10};
    cfg.tiers[49].premium = {5000000, 3140, 5};
    cfg.tiers[59].free = {3000000, 3140, 2};
    cfg.tiers[59].premium = {6000000, 3140, 8};

    return cfg;
}

bool SeasonConfig::IsValid() const noexcept {
    if (version < 1) {
        return false;
    }
    if (seasonId == 0) {
        return false;
    }
    if (name.empty()) {
        return false;
    }
    if (pointsPerTier <= 0) {
        return false;
    }
    if (maxTier < 1 || maxTier > kMaxSeasonConfigTier) {
        return false;
    }
    if (weeklyPointsCap < 0) {
        return false;
    }
    for (const auto& rule : missions) {
        if (rule.pointsPerEvent < 0 || rule.dailyCap < 0) {
            return false;
        }
    }
    for (uint16_t tier = 1; tier <= maxTier; ++tier) {
        if (!IsValidRewardSpec(tiers[tier - 1].free) ||
            !IsValidRewardSpec(tiers[tier - 1].premium)) {
            return false;
        }
    }
    return true;
}

std::optional<SeasonConfig> SeasonConfig::LoadFromJsonString(const std::string& jsonText) {
    if (jsonText.empty()) {
        return std::nullopt;
    }

    const json root = json::parse(jsonText, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded() || !root.is_object() || root.empty()) {
        return std::nullopt;
    }

    SeasonConfig cfg{};
    FillBaselineTierGold(cfg.tiers);

    if (root.contains("version")) {
        int32_t ver = 0;
        if (!ExtractInt32(root, "version", ver) || ver < 1) {
            return std::nullopt;
        }
        cfg.version = ver;
    } else {
        cfg.version = 1;
    }

    int64_t sid = 0;
    if (!ExtractInt64(root, "seasonId", sid) || sid <= 0 ||
        sid > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        return std::nullopt;
    }
    cfg.seasonId = static_cast<uint32_t>(sid);

    if (!ExtractString(root, "name", cfg.name) || cfg.name.empty()) {
        return std::nullopt;
    }

    if (!ExtractInt64(root, "pointsPerTier", cfg.pointsPerTier) || cfg.pointsPerTier <= 0) {
        return std::nullopt;
    }

    int32_t maxTier = 0;
    if (!ExtractInt32(root, "maxTier", maxTier) ||
        maxTier < 1 || maxTier > static_cast<int32_t>(kMaxSeasonConfigTier)) {
        return std::nullopt;
    }
    cfg.maxTier = static_cast<uint16_t>(maxTier);

    if (root.contains("weeklyPointsCap")) {
        if (!ExtractInt32(root, "weeklyPointsCap", cfg.weeklyPointsCap) || cfg.weeklyPointsCap < 0) {
            return std::nullopt;
        }
    } else {
        cfg.weeklyPointsCap = 0;
    }

    const auto missionsIt = root.find("missions");
    if (missionsIt == root.end() || !missionsIt->is_array() || missionsIt->empty()) {
        return std::nullopt;
    }
    std::array<bool, kSeasonMissionTypeCount> seenMissions{};
    for (const auto& entry : *missionsIt) {
        if (!entry.is_object()) {
            return std::nullopt;
        }
        std::string typeKey;
        if (!ExtractString(entry, "type", typeKey)) {
            return std::nullopt;
        }
        auto parsedType = ParseMissionType(typeKey);
        if (!parsedType.has_value()) {
            return std::nullopt;
        }
        const size_t idx = static_cast<size_t>(*parsedType);
        if (seenMissions[idx]) {
            return std::nullopt;
        }
        seenMissions[idx] = true;

        SeasonMissionRule rule{};
        if (!ExtractInt32(entry, "pointsPerEvent", rule.pointsPerEvent) ||
            !ExtractInt32(entry, "dailyCap", rule.dailyCap) ||
            rule.pointsPerEvent < 0 || rule.dailyCap < 0) {
            return std::nullopt;
        }
        cfg.missions[idx] = rule;
    }

    const auto rewardsIt = root.find("rewards");
    if (rewardsIt == root.end() || !rewardsIt->is_array()) {
        return std::nullopt;
    }
    std::array<bool, kMaxSeasonConfigTier> seenTiers{};
    for (const auto& entry : *rewardsIt) {
        if (!entry.is_object()) {
            return std::nullopt;
        }
        int32_t tier = 0;
        if (!ExtractInt32(entry, "tier", tier) ||
            tier < 1 || tier > static_cast<int32_t>(cfg.maxTier) ||
            seenTiers[tier - 1]) {
            return std::nullopt;
        }
        seenTiers[tier - 1] = true;

        const auto freeIt = entry.find("free");
        const auto premIt = entry.find("premium");
        if (freeIt == entry.end() || premIt == entry.end()) {
            return std::nullopt;
        }
        SeasonRewardSpec freeSpec{};
        SeasonRewardSpec premSpec{};
        if (!ParseRewardSpec(*freeIt, freeSpec) || !ParseRewardSpec(*premIt, premSpec)) {
            return std::nullopt;
        }
        cfg.tiers[tier - 1].free = freeSpec;
        cfg.tiers[tier - 1].premium = premSpec;
    }

    if (!cfg.IsValid()) {
        return std::nullopt;
    }
    return cfg;
}

std::optional<SeasonConfig> SeasonConfig::LoadFromJsonFile(const std::string& path) {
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

SeasonConfig SeasonConfig::LoadOrDefault(const std::string& path) {
    if (auto parsed = LoadFromJsonFile(path)) {
        return *parsed;
    }
    return Defaults();
}

const SeasonMissionRule* SeasonConfig::MissionRule(SeasonMissionType type) const noexcept {
    const size_t idx = static_cast<size_t>(type);
    if (idx >= kSeasonMissionTypeCount) {
        return nullptr;
    }
    return &missions[idx];
}

const SeasonRewardSpec* SeasonConfig::RewardFor(uint16_t tier, bool premiumTrack) const noexcept {
    if (tier == 0 || tier > maxTier || tier > kMaxSeasonConfigTier) {
        return nullptr;
    }
    const SeasonTierRewards& row = tiers[tier - 1];
    return premiumTrack ? &row.premium : &row.free;
}

bool SeasonConfig::ApplySidecarOverlay(const ActiveSeasonPayload& payload) {
    if (!payload.active || payload.isDefault || payload.seasonId == 0) {
        return false;
    }
    SeasonConfig candidate = *this;
    candidate.seasonId = payload.seasonId;
    if (!payload.name.empty()) {
        candidate.name = payload.name;
    }
    if (payload.pointsPerTier > 0) {
        candidate.pointsPerTier = payload.pointsPerTier;
    }
    if (payload.maxTier >= 1 && payload.maxTier <= kMaxSeasonConfigTier) {
        candidate.maxTier = payload.maxTier;
    }
    if (!candidate.IsValid()) {
        return false;
    }
    *this = std::move(candidate);
    return true;
}

const SeasonConfig& ActiveSeasonConfig() noexcept {
    return ActiveSeasonConfigStorage();
}

void SetActiveSeasonConfig(SeasonConfig config) {
    if (config.IsValid()) {
        ActiveSeasonConfigStorage() = std::move(config);
    }
}

void ResetActiveSeasonConfig() {
    ActiveSeasonConfigStorage() = SeasonConfig::Defaults();
}

} // namespace wydm
