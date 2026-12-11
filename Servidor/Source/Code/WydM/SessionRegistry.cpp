#include "WydM/SessionRegistry.h"

namespace wydm {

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
    fresh.seasonState.seasonId = 1;
    sessions_[conn] = std::move(fresh);
}

void PlayerSessionRegistry::ClearConn(int conn) {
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

bool PlayerSessionRegistry::IsBound(int conn) const noexcept {
    return sessions_.find(conn) != sessions_.end();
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
