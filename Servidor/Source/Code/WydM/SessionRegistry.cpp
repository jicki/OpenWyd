#include "WydM/SessionRegistry.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>

namespace wydm {

namespace {

void ApplyClaimedRewardTokenToBitmaps(const std::string& token,
                                      uint64_t& freeBitmap,
                                      uint64_t& premiumBitmap) {
    bool isPremium = false;
    const char* tierStr = nullptr;
    if (token.rfind("free:", 0) == 0) {
        isPremium = false;
        tierStr = token.c_str() + 5;
    } else if (token.rfind("premium:", 0) == 0) {
        isPremium = true;
        tierStr = token.c_str() + 8;
    } else {
        return;
    }
    if (*tierStr == '\0') {
        return;
    }
    errno = 0;
    char* endPtr = nullptr;
    unsigned long tier = std::strtoul(tierStr, &endPtr, 10);
    if (errno != 0 || endPtr == nullptr || *endPtr != '\0' || tier == 0 || tier > kMaxSeasonPassTier) {
        return;
    }
    const uint64_t mask = uint64_t{1} << (tier - 1);
    if (isPremium) {
        premiumBitmap |= mask;
    } else {
        freeBitmap |= mask;
    }
}

} // namespace

void PlayerSessionRegistry::BindSession(int conn,
                                        std::string accountName,
                                        int slot,
                                        int64_t persistentAccountId,
                                        int64_t persistentCharacterId) {
    BoundPlayerSession fresh{};
    fresh.accountName = std::move(accountName);
    fresh.slot = slot;
    fresh.accountId = persistentAccountId > 0 ? persistentAccountId : 0;
    fresh.characterId = persistentCharacterId > 0 ? persistentCharacterId : 0;
    fresh.generation = ++nextGeneration_;
    fresh.hydrated = (fresh.accountId > 0 && fresh.characterId > 0);
    fresh.seasonState.seasonId = 1;
    sessions_[conn] = std::move(fresh);
}

uint64_t PlayerSessionRegistry::BeginPendingBind(int conn, std::string accountName, int slot) {
    BoundPlayerSession fresh{};
    fresh.accountName = std::move(accountName);
    fresh.slot = slot;
    fresh.accountId = 0;
    fresh.characterId = 0;
    fresh.generation = ++nextGeneration_;
    fresh.hydrated = false;
    fresh.seasonState.seasonId = 1;
    const uint64_t gen = fresh.generation;
    sessions_[conn] = std::move(fresh);
    return gen;
}

bool PlayerSessionRegistry::ApplyHydratedSession(int conn,
                                                 uint64_t generation,
                                                 const HydratedSessionData& data) {
    if (generation == 0 || data.accountId <= 0 || data.characterId <= 0) {
        return false;
    }
    auto it = sessions_.find(conn);
    if (it == sessions_.end() || it->second.generation != generation) {
        return false;
    }

    BoundPlayerSession& s = it->second;
    s.accountId = data.accountId;
    s.characterId = data.characterId;
    s.hydrated = true;

    s.presets = SkillPresetManager{};
    for (const auto& preset : data.presets) {
        if (preset.presetIndex < 0 || static_cast<size_t>(preset.presetIndex) >= kMaxSkillPresets) {
            continue;
        }
        HotbarSlots slots{};
        slots.fill(kEmptySkillSlot);
        const size_t count = std::min(preset.hotbarSlots.size(), kHotbarSlotCount);
        for (size_t i = 0; i < count; ++i) {
            const int32_t raw = preset.hotbarSlots[i];
            if (raw >= std::numeric_limits<int16_t>::min() &&
                raw <= std::numeric_limits<int16_t>::max()) {
                slots[i] = static_cast<int16_t>(raw);
            }
        }
        s.presets.LoadHydratedPreset(static_cast<uint8_t>(preset.presetIndex), slots, preset.name, preset.isActive);
    }

    s.enhancePity = data.pityCounter >= 0 ? static_cast<int>(data.pityCounter) : 0;

    s.seasonState = SeasonAccountState{};
    s.seasonState.seasonId = data.seasonId > 0 ? data.seasonId : 1;
    s.seasonState.points = data.seasonPoints >= 0 ? data.seasonPoints : 0;
    s.seasonState.tier = data.seasonTier <= kMaxSeasonPassTier ? data.seasonTier : kMaxSeasonPassTier;
    s.seasonState.premiumUnlocked = data.seasonPremiumUnlocked;
    s.seasonState.freeClaimedBitmap = data.freeClaimedBitmap;
    s.seasonState.premiumClaimedBitmap = data.premiumClaimedBitmap;
    for (const auto& token : data.claimedRewards) {
        ApplyClaimedRewardTokenToBitmaps(token, s.seasonState.freeClaimedBitmap, s.seasonState.premiumClaimedBitmap);
    }
    s.seasonState.missionDayKey = data.missionDayKey > 0 ? data.missionDayKey : 0;
    for (size_t i = 0; i < kSeasonMissionTypeCount && i < data.dailyMissionPoints.size(); ++i) {
        s.seasonState.dailyMissionPoints[i] = data.dailyMissionPoints[i] > 0 ? data.dailyMissionPoints[i] : 0;
    }
    s.seasonState.missionWeekKey = data.missionWeekKey > 0 ? data.missionWeekKey : 0;
    s.seasonState.weeklyPointsAwarded = data.weeklyPointsAwarded > 0 ? data.weeklyPointsAwarded : 0;

    return true;
}

void PlayerSessionRegistry::ClearConn(int conn) {
    ++nextGeneration_;
    sessions_.erase(conn);
}

int64_t PlayerSessionRegistry::AccountIdFor(int conn) const noexcept {
    auto it = sessions_.find(conn);
    return it == sessions_.end() ? 0 : it->second.accountId;
}

int64_t PlayerSessionRegistry::CharacterIdFor(int conn) const noexcept {
    auto it = sessions_.find(conn);
    return it == sessions_.end() ? 0 : it->second.characterId;
}

uint64_t PlayerSessionRegistry::GenerationFor(int conn) const noexcept {
    auto it = sessions_.find(conn);
    return it == sessions_.end() ? 0 : it->second.generation;
}

bool PlayerSessionRegistry::IsBound(int conn) const noexcept {
    return sessions_.find(conn) != sessions_.end();
}

bool PlayerSessionRegistry::IsHydrated(int conn) const noexcept {
    auto it = sessions_.find(conn);
    return it != sessions_.end() && it->second.hydrated;
}

BoundPlayerSession& PlayerSessionRegistry::EnsureConn(int conn) {
    auto it = sessions_.find(conn);
    if (it == sessions_.end()) {
        BoundPlayerSession fresh{};
        fresh.seasonState.seasonId = 1;
        it = sessions_.emplace(conn, std::move(fresh)).first;
    }
    return it->second;
}

SkillPresetManager& PlayerSessionRegistry::PresetsFor(int conn) {
    return EnsureConn(conn).presets;
}

SkillCooldownTable& PlayerSessionRegistry::CooldownsFor(int conn) {
    return EnsureConn(conn).cooldowns;
}

int& PlayerSessionRegistry::EnhancePityFor(int conn) {
    return EnsureConn(conn).enhancePity;
}

SeasonAccountState& PlayerSessionRegistry::SeasonStateFor(int conn, uint32_t activeSeasonId) {
    BoundPlayerSession& s = EnsureConn(conn);
    if (s.seasonState.seasonId != activeSeasonId) {
        SeasonPassEngine engine;
        engine.SwitchSeason(s.seasonState, activeSeasonId);
    }
    return s.seasonState;
}

PlayerSessionRegistry& PlayerSessionRegistry::Default() {
    static PlayerSessionRegistry instance;
    return instance;
}

} // namespace wydm
