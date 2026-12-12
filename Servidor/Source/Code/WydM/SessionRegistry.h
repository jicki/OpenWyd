#pragma once

#include "WydM/SeasonPass.h"
#include "WydM/SidecarClient.h"
#include "WydM/SkillPresets.h"
#include "WydM/TranscendenceSkills.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace wydm {

struct BoundPlayerSession {
    std::string accountName;
    int slot = -1;
    int64_t accountId = 0;
    int64_t characterId = 0;
    uint64_t generation = 0;
    bool hydrated = false;
    SkillPresetManager presets;
    SkillCooldownTable cooldowns;
    int enhancePity = 0;
    SeasonAccountState seasonState{};
};

class PlayerSessionRegistry {
public:
    void BindSession(int conn,
                     std::string accountName,
                     int slot,
                     int64_t persistentAccountId,
                     int64_t persistentCharacterId);

    uint64_t BeginPendingBind(int conn, std::string accountName, int slot);
    bool ApplyHydratedSession(int conn, uint64_t generation, const HydratedSessionData& data);

    void ClearConn(int conn);

    int64_t AccountIdFor(int conn) const noexcept;
    int64_t CharacterIdFor(int conn) const noexcept;
    uint64_t GenerationFor(int conn) const noexcept;
    bool IsBound(int conn) const noexcept;
    bool IsHydrated(int conn) const noexcept;

    SkillPresetManager& PresetsFor(int conn);
    SkillCooldownTable& CooldownsFor(int conn);
    int& EnhancePityFor(int conn);
    SeasonAccountState& SeasonStateFor(int conn, uint32_t activeSeasonId);

    static PlayerSessionRegistry& Default();

private:
    BoundPlayerSession& EnsureConn(int conn);

    std::unordered_map<int, BoundPlayerSession> sessions_;
    uint64_t nextGeneration_ = 0;
};

} // namespace wydm
