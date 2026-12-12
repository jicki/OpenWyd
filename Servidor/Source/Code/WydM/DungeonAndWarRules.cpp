#include "WydM/DungeonAndWarRules.h"

#include <algorithm>

namespace wydm {

NightmareSession::NightmareSession(NightmareTier tier, size_t maxParties, uint64_t durationSec)
    : tier_(tier), maxParties_(maxParties), durationSec_(durationSec) {}

void NightmareSession::Start(uint64_t nowSec) {
    active_ = true;
    currentWave_ = 1;
    endSec_ = nowSec + durationSec_;
    participants_.clear();
    participantSet_.clear();
}

void NightmareSession::ExtendDurationFrom(uint64_t nowSec) noexcept {
    if (!active_) {
        return;
    }
    endSec_ = nowSec + durationSec_;
}

bool NightmareSession::TryEnter(int playerId, bool hasTicket) {
    if (!active_ || !hasTicket || playerId <= 0) {
        return false;
    }
    if (participants_.size() >= maxParties_) {
        return false;
    }
    if (participantSet_.find(playerId) != participantSet_.end()) {
        return false;
    }
    participants_.push_back(playerId);
    participantSet_.insert(playerId);
    return true;
}

bool NightmareSession::AdvanceWave() {
    if (!active_ || currentWave_ >= 3) {
        return false;
    }
    ++currentWave_;
    return true;
}

std::vector<int> NightmareSession::Tick(uint64_t nowSec) {
    if (!active_ || nowSec < endSec_) {
        return {};
    }
    return ForceClear();
}

std::vector<int> NightmareSession::ForceClear() {
    active_ = false;
    currentWave_ = 0;
    std::vector<int> evicted = std::move(participants_);
    participants_.clear();
    participantSet_.clear();
    return evicted;
}

bool KefraStateMachine::OnBossKilled(uint16_t killerGuild,
                                     uint64_t nowSec,
                                     uint64_t buffDurationSec,
                                     uint64_t resetPeriodSec) {
    if (state_.dead) {
        return false;
    }
    state_.dead = true;
    state_.killerGuild = killerGuild;
    state_.killedAtSec = nowSec;
    state_.buffExpiresSec = nowSec + buffDurationSec;
    state_.nextResetSec = nowSec + resetPeriodSec;
    return true;
}

void KefraStateMachine::Tick(uint64_t nowSec) {
    if (state_.dead && nowSec >= state_.nextResetSec) {
        state_ = KefraSnapshot{};
    }
}

bool KefraStateMachine::IsGlobalBuffActive(uint64_t nowSec) const noexcept {
    return state_.dead && nowSec < state_.buffExpiresSec;
}

uint64_t KefraStateMachine::RemainingBuffSeconds(uint64_t nowSec) const noexcept {
    if (!IsGlobalBuffActive(nowSec)) {
        return 0;
    }
    return state_.buffExpiresSec - nowSec;
}

bool RoyalArenaMatch::Enqueue(int playerId, int rating) {
    if (started_ || playerId <= 0) {
        return false;
    }
    if (playerIndex_.find(playerId) != playerIndex_.end()) {
        return false;
    }
    playerIndex_[playerId] = entries_.size();
    entries_.push_back(Entry{playerId, rating, -1, 0, 0, 0, true});
    return true;
}

bool RoyalArenaMatch::RemoveDisconnected(int playerId, RoyalArenaSummary* outSettlement) {
    auto it = playerIndex_.find(playerId);
    if (it == playerIndex_.end()) {
        return false;
    }

    if (!started_) {
        const size_t idx = it->second;
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(idx));
        playerIndex_.clear();
        for (size_t i = 0; i < entries_.size(); ++i) {
            playerIndex_[entries_[i].playerId] = i;
        }
        return true;
    }

    if (finished_) {
        return false;
    }

    Entry& entry = entries_[it->second];
    if (!entry.active) {
        return false;
    }
    entry.active = false;

    size_t activeTeam0 = 0;
    size_t activeTeam1 = 0;
    for (const auto& e : entries_) {
        if (!e.active) {
            continue;
        }
        if (e.team == 0) {
            ++activeTeam0;
        } else if (e.team == 1) {
            ++activeTeam1;
        }
    }

    const size_t activeTotal = activeTeam0 + activeTeam1;
    if (activeTotal <= 1 || activeTeam0 == 0 || activeTeam1 == 0) {
        if (activeTeam0 > 0 && activeTeam1 == 0) {
            forfeitWinnerTeam_ = 0;
        } else if (activeTeam1 > 0 && activeTeam0 == 0) {
            forfeitWinnerTeam_ = 1;
        } else {
            forfeitWinnerTeam_ = -1;
        }
        RoyalArenaSummary settled = Finalize();
        if (outSettlement != nullptr) {
            *outSettlement = settled;
        }
    }
    return true;
}

bool RoyalArenaMatch::StartMatch() {
    if (started_ || entries_.size() < 2) {
        return false;
    }
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        if (a.rating != b.rating) {
            return a.rating > b.rating;
        }
        return a.playerId < b.playerId;
    });

    playerIndex_.clear();
    for (size_t i = 0; i < entries_.size(); ++i) {
        // Snake draft: 0, 1, 1, 0, 0, 1, 1, 0 ...
        const size_t round = i / 2;
        const int team = (round % 2 == 0) ? static_cast<int>(i % 2) : static_cast<int>(1 - (i % 2));
        entries_[i].team = team;
        entries_[i].points = 10; // Base survival points
        entries_[i].active = true;
        playerIndex_[entries_[i].playerId] = i;
    }
    started_ = true;
    finished_ = false;
    forfeitWinnerTeam_ = -2;
    lastSummary_ = RoyalArenaSummary{};
    return true;
}

bool RoyalArenaMatch::RecordKill(int killerId, int victimId) {
    if (!started_ || finished_ || killerId == victimId) {
        return false;
    }
    auto itK = playerIndex_.find(killerId);
    auto itV = playerIndex_.find(victimId);
    if (itK == playerIndex_.end() || itV == playerIndex_.end()) {
        return false;
    }
    Entry& killer = entries_[itK->second];
    Entry& victim = entries_[itV->second];
    if (!killer.active || !victim.active || killer.team == victim.team) {
        return false;
    }
    killer.kills += 1;
    killer.points += 25;
    victim.deaths += 1;
    victim.points = std::max(0, victim.points - 5);
    return true;
}

RoyalArenaSummary RoyalArenaMatch::Finalize() {
    RoyalArenaSummary summary{};
    if (!started_) {
        return summary;
    }
    finished_ = true;
    summary.completed = true;

    bool hasAnyActive = false;
    for (const auto& e : entries_) {
        if (e.active) {
            hasAnyActive = true;
            break;
        }
    }

    int bestPoints = -1;
    int bestPlayer = 0;
    for (const auto& e : entries_) {
        if (e.team == 0 || e.team == 1) {
            summary.teamScores[static_cast<size_t>(e.team)] += e.points;
        }
        if (hasAnyActive && !e.active) {
            continue;
        }
        if (e.points > bestPoints || (e.points == bestPoints && (bestPlayer == 0 || e.playerId < bestPlayer))) {
            bestPoints = e.points;
            bestPlayer = e.playerId;
        }
    }
    summary.mvpPlayerId = bestPlayer;
    if (forfeitWinnerTeam_ != -2) {
        summary.winnerTeam = forfeitWinnerTeam_;
    } else if (summary.teamScores[0] > summary.teamScores[1]) {
        summary.winnerTeam = 0;
    } else if (summary.teamScores[1] > summary.teamScores[0]) {
        summary.winnerTeam = 1;
    } else {
        summary.winnerTeam = -1;
    }
    lastSummary_ = summary;
    return summary;
}

void RoyalArenaMatch::Reset() noexcept {
    started_ = false;
    finished_ = false;
    forfeitWinnerTeam_ = -2;
    lastSummary_ = RoyalArenaSummary{};
    entries_.clear();
    playerIndex_.clear();
}

bool RoyalArenaMatch::IsParticipant(int playerId) const noexcept {
    auto it = playerIndex_.find(playerId);
    if (it == playerIndex_.end()) {
        return false;
    }
    return entries_[it->second].active;
}

size_t RoyalArenaMatch::ActiveCount() const noexcept {
    size_t count = 0;
    for (const auto& e : entries_) {
        if (e.active) {
            ++count;
        }
    }
    return count;
}

size_t RoyalArenaMatch::TeamSize(int teamIdx) const noexcept {
    size_t count = 0;
    for (const auto& e : entries_) {
        if (e.team == teamIdx && e.active) {
            ++count;
        }
    }
    return count;
}

int RoyalArenaMatch::TeamOf(int playerId) const noexcept {
    auto it = playerIndex_.find(playerId);
    return it == playerIndex_.end() ? -1 : entries_[it->second].team;
}

int RoyalArenaMatch::TeamScore(int teamIdx) const noexcept {
    if (teamIdx != 0 && teamIdx != 1) {
        return 0;
    }
    int score = 0;
    for (const auto& e : entries_) {
        if (e.team == teamIdx) {
            score += e.points;
        }
    }
    return score;
}

std::vector<int> RoyalArenaMatch::ActiveParticipants() const {
    std::vector<int> out;
    out.reserve(entries_.size());
    for (const auto& e : entries_) {
        if (e.active) {
            out.push_back(e.playerId);
        }
    }
    return out;
}

void KingdomAndSiegeController::StartKingdomWar() noexcept {
    kingdomWarActive_ = true;
    blueScore_ = 0;
    redScore_ = 0;
}

void KingdomAndSiegeController::AddKingdomScore(KingdomSide side, int delta) noexcept {
    if (!kingdomWarActive_ || delta <= 0) {
        return;
    }
    if (side == KingdomSide::Blue) {
        blueScore_ += delta;
    } else if (side == KingdomSide::Red) {
        redScore_ += delta;
    }
}

KingdomWarResult KingdomAndSiegeController::FinishKingdomWar() noexcept {
    kingdomWarActive_ = false;
    KingdomWarResult res{};
    res.blueScore = blueScore_;
    res.redScore = redScore_;
    if (blueScore_ > redScore_) {
        res.winner = KingdomSide::Blue;
    } else if (redScore_ > blueScore_) {
        res.winner = KingdomSide::Red;
    } else {
        res.winner = KingdomSide::Draw;
    }
    return res;
}

void KingdomAndSiegeController::SetGuildAlly(uint16_t guildA, uint16_t guildB) {
    if (guildA == 0 || guildB == 0 || guildA == guildB) {
        return;
    }
    ClearGuildWar(guildA, guildB);
    // Unlink any previous ally partners symmetrically before assigning the new pair.
    if (uint16_t prevA = GetGuildAlly(guildA); prevA != 0 && prevA != guildB) {
        guildAlly_.erase(prevA);
    }
    if (uint16_t prevB = GetGuildAlly(guildB); prevB != 0 && prevB != guildA) {
        guildAlly_.erase(prevB);
    }
    guildAlly_[guildA] = guildB;
    guildAlly_[guildB] = guildA;
}

void KingdomAndSiegeController::DeclareGuildWar(uint16_t guildA, uint16_t guildB) {
    if (guildA == 0 || guildB == 0 || guildA == guildB) {
        return;
    }
    if (GetGuildAlly(guildA) == guildB) {
        guildAlly_.erase(guildA);
        guildAlly_.erase(guildB);
    }
    // Unlink any previous war opponents symmetrically before declaring the new war.
    if (uint16_t prevA = GetGuildWar(guildA); prevA != 0 && prevA != guildB) {
        guildWar_.erase(prevA);
    }
    if (uint16_t prevB = GetGuildWar(guildB); prevB != 0 && prevB != guildA) {
        guildWar_.erase(prevB);
    }
    guildWar_[guildA] = guildB;
    guildWar_[guildB] = guildA;
}

void KingdomAndSiegeController::ClearGuildWar(uint16_t guildA, uint16_t guildB) {
    if (guildA != 0 && GetGuildWar(guildA) == guildB) {
        guildWar_.erase(guildA);
    }
    if (guildB != 0 && GetGuildWar(guildB) == guildA) {
        guildWar_.erase(guildB);
    }
}

uint16_t KingdomAndSiegeController::GetGuildAlly(uint16_t guildId) const noexcept {
    auto it = guildAlly_.find(guildId);
    return it == guildAlly_.end() ? 0u : it->second;
}

uint16_t KingdomAndSiegeController::GetGuildWar(uint16_t guildId) const noexcept {
    auto it = guildWar_.find(guildId);
    return it == guildWar_.end() ? 0u : it->second;
}

bool KingdomAndSiegeController::HasDiplomacyConflict(uint16_t guildId) const noexcept {
    uint16_t war = GetGuildWar(guildId);
    uint16_t ally = GetGuildAlly(guildId);
    return war != 0 && war == ally;
}

bool KingdomAndSiegeController::TransferZoneOwnership(size_t zoneIdx,
                                                      uint16_t newOwnerGuild,
                                                      std::array<uint16_t, 5>& chargedGuildList) {
    if (zoneIdx >= zoneOwners_.size()) {
        return false;
    }
    const uint16_t oldOwner = chargedGuildList[zoneIdx];
    zoneOwners_[zoneIdx] = newOwnerGuild;
    chargedGuildList[zoneIdx] = newOwnerGuild;

    if (oldOwner != 0 && newOwnerGuild != 0 && oldOwner != newOwnerGuild) {
        ClearGuildWar(oldOwner, newOwnerGuild);
    }
    return true;
}

uint16_t KingdomAndSiegeController::GetZoneOwner(size_t zoneIdx) const noexcept {
    return zoneIdx < zoneOwners_.size() ? zoneOwners_[zoneIdx] : 0u;
}

void KingdomAndSiegeController::ReconcileLegacyTables(uint16_t* guildWarTable,
                                                      uint16_t* guildAllyTable,
                                                      size_t tableLen,
                                                      uint16_t oldOwner,
                                                      uint16_t newOwner) noexcept {
    if (guildWarTable == nullptr || guildAllyTable == nullptr) {
        return;
    }
    if (oldOwner < tableLen && newOwner < tableLen && oldOwner != 0 && newOwner != 0 && oldOwner != newOwner) {
        if (guildWarTable[oldOwner] == newOwner) {
            guildWarTable[oldOwner] = 0;
        }
        if (guildWarTable[newOwner] == oldOwner) {
            guildWarTable[newOwner] = 0;
        }
    }
    if (newOwner < tableLen && newOwner != 0) {
        uint16_t peer = guildWarTable[newOwner];
        if (peer != 0 && peer == guildAllyTable[newOwner]) {
            guildWarTable[newOwner] = 0;
            if (peer < tableLen && guildWarTable[peer] == newOwner) {
                guildWarTable[peer] = 0;
            }
        }
    }
}

NightmareSession& DefaultNightmareSession(NightmareTier tier) {
    static NightmareSession normal(NightmareTier::Normal, 3, 900);
    static NightmareSession mystic(NightmareTier::Mystic, 3, 900);
    static NightmareSession arcan(NightmareTier::Arcan, 3, 900);
    switch (tier) {
        case NightmareTier::Normal: return normal;
        case NightmareTier::Mystic: return mystic;
        case NightmareTier::Arcan:  return arcan;
    }
    return normal;
}

KefraStateMachine& DefaultKefraState() {
    static KefraStateMachine instance;
    return instance;
}

RoyalArenaMatch& DefaultRoyalArenaMatch() {
    static RoyalArenaMatch instance;
    return instance;
}

KingdomAndSiegeController& DefaultSiegeController() {
    static KingdomAndSiegeController instance;
    return instance;
}

} // namespace wydm
