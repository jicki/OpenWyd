#pragma once

#include "WydM/SeasonPass.h"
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

    void ClearConn(int conn);

    int64_t AccountIdFor(int conn) const noexcept;
    int64_t CharacterIdFor(int conn) const noexcept;
    bool IsBound(int conn) const noexcept;

    SkillPresetManager& PresetsFor(int conn);
    SkillCooldownTable& CooldownsFor(int conn);
    int& EnhancePityFor(int conn);
    SeasonAccountState& SeasonStateFor(int conn, uint32_t activeSeasonId);

    static PlayerSessionRegistry& Default();

private:
    BoundPlayerSession& EnsureConn(int conn);

    std::unordered_map<int, BoundPlayerSession> sessions_;
};

} // namespace wydm
