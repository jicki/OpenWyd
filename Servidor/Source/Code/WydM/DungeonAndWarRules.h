#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wydm {

enum class NightmareTier : uint8_t {
    Normal = 0,
    Mystic = 1,
    Arcan = 2,
};

class NightmareSession {
public:
    NightmareSession(NightmareTier tier, size_t maxParties, uint64_t durationSec);

    void Start(uint64_t nowSec);
    void ExtendDurationFrom(uint64_t nowSec) noexcept;
    bool TryEnter(int playerId, bool hasTicket);
    bool AdvanceWave();
    std::vector<int> Tick(uint64_t nowSec);
    std::vector<int> ForceClear();

    bool IsActive() const noexcept { return active_; }
    int CurrentWave() const noexcept { return currentWave_; }
    size_t ParticipantCount() const noexcept { return participants_.size(); }
    NightmareTier Tier() const noexcept { return tier_; }

private:
    NightmareTier tier_;
    size_t maxParties_;
    uint64_t durationSec_;
    uint64_t endSec_ = 0;
    bool active_ = false;
    int currentWave_ = 0;
    std::vector<int> participants_;
    std::unordered_set<int> participantSet_;
};

struct KefraSnapshot {
    bool dead = false;
    uint16_t killerGuild = 0;
    uint64_t killedAtSec = 0;
    uint64_t buffExpiresSec = 0;
    uint64_t nextResetSec = 0;
};

class KefraStateMachine {
public:
    bool OnBossKilled(uint16_t killerGuild, uint64_t nowSec, uint64_t buffDurationSec, uint64_t resetPeriodSec);
    void Tick(uint64_t nowSec);

    bool IsDead() const noexcept { return state_.dead; }
    uint16_t KillerGuild() const noexcept { return state_.killerGuild; }
    bool IsGlobalBuffActive(uint64_t nowSec) const noexcept;
    uint64_t RemainingBuffSeconds(uint64_t nowSec) const noexcept;

    KefraSnapshot ExportSnapshot() const noexcept { return state_; }
    void RestoreSnapshot(const KefraSnapshot& snap) noexcept { state_ = snap; }

private:
    KefraSnapshot state_{};
};

struct RoyalArenaSummary {
    bool completed = false;
    int winnerTeam = -1; // -1 = draw, 0 = team A, 1 = team B
    int mvpPlayerId = 0;
    std::array<int, 2> teamScores{0, 0};
};

class RoyalArenaMatch {
public:
    bool Enqueue(int playerId, int rating);
    bool RemoveDisconnected(int playerId, RoyalArenaSummary* outSettlement = nullptr);
    bool StartMatch();
    bool RecordKill(int killerId, int victimId);
    RoyalArenaSummary Finalize();
    void Reset() noexcept;

    bool IsStarted() const noexcept { return started_; }
    bool IsFinished() const noexcept { return finished_; }
    bool IsActive() const noexcept { return started_ && !finished_; }
    bool IsParticipant(int playerId) const noexcept;
    size_t QueueSize() const noexcept { return entries_.size(); }
    size_t ActiveCount() const noexcept;
    size_t TeamSize(int teamIdx) const noexcept;
    int TeamOf(int playerId) const noexcept;
    int TeamScore(int teamIdx) const noexcept;
    std::vector<int> ActiveParticipants() const;
    const RoyalArenaSummary& LastSummary() const noexcept { return lastSummary_; }

private:
    struct Entry {
        int playerId = 0;
        int rating = 0;
        int team = -1;
        int kills = 0;
        int deaths = 0;
        int points = 0;
        bool active = true;
    };

    bool started_ = false;
    bool finished_ = false;
    int forfeitWinnerTeam_ = -2; // -2 = no forfeit override, -1 = draw, 0/1 = winning team
    RoyalArenaSummary lastSummary_{};
    std::vector<Entry> entries_;
    std::unordered_map<int, size_t> playerIndex_;
};

enum class KingdomSide : uint8_t {
    Draw = 0,
    Blue = 1,
    Red = 2,
};

struct KingdomWarResult {
    KingdomSide winner = KingdomSide::Draw;
    int blueScore = 0;
    int redScore = 0;
};

class KingdomAndSiegeController {
public:
    void StartKingdomWar() noexcept;
    void AddKingdomScore(KingdomSide side, int delta) noexcept;
    KingdomWarResult FinishKingdomWar() noexcept;
    bool IsKingdomWarActive() const noexcept { return kingdomWarActive_; }

    void SetGuildAlly(uint16_t guildA, uint16_t guildB);
    void DeclareGuildWar(uint16_t guildA, uint16_t guildB);
    void ClearGuildWar(uint16_t guildA, uint16_t guildB);
    uint16_t GetGuildAlly(uint16_t guildId) const noexcept;
    uint16_t GetGuildWar(uint16_t guildId) const noexcept;
    bool HasDiplomacyConflict(uint16_t guildId) const noexcept;

    bool TransferZoneOwnership(size_t zoneIdx, uint16_t newOwnerGuild, std::array<uint16_t, 5>& chargedGuildList);
    uint16_t GetZoneOwner(size_t zoneIdx) const noexcept;

    // Synchronize diplomacy/ownership back onto TMSrv global arrays safely.
    void ReconcileLegacyTables(uint16_t* guildWarTable,
                               uint16_t* guildAllyTable,
                               size_t tableLen,
                               uint16_t oldOwner,
                               uint16_t newOwner) noexcept;

private:
    bool kingdomWarActive_ = false;
    int blueScore_ = 0;
    int redScore_ = 0;
    std::array<uint16_t, 5> zoneOwners_{0, 0, 0, 0, 0};
    std::unordered_map<uint16_t, uint16_t> guildWar_;
    std::unordered_map<uint16_t, uint16_t> guildAlly_;
};

NightmareSession& DefaultNightmareSession(NightmareTier tier);
KefraStateMachine& DefaultKefraState();
RoyalArenaMatch& DefaultRoyalArenaMatch();
KingdomAndSiegeController& DefaultSiegeController();

} // namespace wydm
