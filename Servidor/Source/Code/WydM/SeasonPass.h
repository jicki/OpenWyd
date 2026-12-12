#pragma once

#include "WydM/SeasonConfig.h"
#include "WydM/SidecarClient.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace wydm {

constexpr uint16_t kMaxSeasonPassTier = 60;

enum class SeasonEventType : uint8_t {
    MobKill = 1,
    BossKill = 2,
    QuestComplete = 3,
    WarParticipation = 4,
};

struct SeasonEvent {
    uint32_t seasonId = 1;
    SeasonEventType type = SeasonEventType::MobKill;
    int64_t points = 0;
};

struct SeasonAccountState {
    uint32_t seasonId = 1;
    int64_t points = 0;
    uint16_t tier = 0;
    bool premiumUnlocked = false;
    uint64_t freeClaimedBitmap = 0;
    uint64_t premiumClaimedBitmap = 0;
    int32_t missionDayKey = 0;
    std::array<int32_t, kSeasonMissionTypeCount> dailyMissionPoints{};
    int32_t missionWeekKey = 0;
    int32_t weeklyPointsAwarded = 0;
};

struct SeasonDelta {
    bool applied = false;
    int64_t pointsAdded = 0;
    uint16_t previousTier = 0;
    uint16_t newTier = 0;
};

enum class ClaimError : uint8_t {
    None = 0,
    ErrSeasonMismatch = 1,
    ErrInvalidTier = 2,
    ErrTierNotReached = 3,
    ErrPremiumRequired = 4,
    ErrAlreadyClaimed = 5,
    ErrPersistenceFailed = 6,
    ErrInventoryFull = 7,
};

struct ClaimResult {
    bool ok = false;
    ClaimError error = ClaimError::None;
    uint16_t claimedTier = 0;
    bool premiumTrack = false;
    int64_t goldReward = 0;
    short itemIndex = 0;
    int32_t itemCount = 0;
};

using CanGrantItemFn = std::function<bool(short itemIndex, int32_t itemCount)>;
using GrantItemFn = std::function<bool(short itemIndex, int32_t itemCount)>;
using GrantGoldFn = std::function<void(int64_t goldAmount)>;

int32_t SeasonDayKeyFromEpoch(int64_t epochSec) noexcept;
int32_t SeasonWeekKeyFromEpoch(int64_t epochSec) noexcept;

class SeasonPassEngine {
public:
    SeasonPassEngine(int64_t pointsPerTier = 100, uint16_t maxTier = 50);
    explicit SeasonPassEngine(const SeasonConfig& config);

    SeasonDelta ApplyEvent(SeasonAccountState& state, const SeasonEvent& ev) const noexcept;
    int32_t RecordMissionEvent(SeasonAccountState& state,
                               SeasonMissionType missionType,
                               int32_t dayKey,
                               const SeasonConfig& cfg,
                               SeasonDelta* outDelta = nullptr,
                               int32_t weekKey = 0) const noexcept;

    ClaimResult ClaimMilestone(SeasonAccountState& state,
                               uint32_t seasonId,
                               uint16_t tier,
                               bool premiumTrack) const noexcept;
    ClaimResult ClaimAndSyncMilestone(SeasonAccountState& state,
                                      uint32_t seasonId,
                                      uint16_t tier,
                                      bool premiumTrack,
                                      int64_t accountId,
                                      SidecarClient* sidecar) const;

    ClaimResult ClaimRewardWithItemGrant(SeasonAccountState& state,
                                         uint32_t seasonId,
                                         uint16_t tier,
                                         bool premiumTrack,
                                         const SeasonConfig& cfg,
                                         const GrantItemFn& grantItemFn,
                                         const GrantGoldFn& grantGoldFn = nullptr) const;

    ClaimResult ClaimAndSyncReward(SeasonAccountState& state,
                                   uint32_t seasonId,
                                   uint16_t tier,
                                   bool premiumTrack,
                                   const SeasonConfig& cfg,
                                   int64_t accountId,
                                   SidecarClient* sidecar,
                                   const CanGrantItemFn& canGrantItemFn,
                                   const GrantItemFn& grantItemFn,
                                   const GrantGoldFn& grantGoldFn = nullptr) const;

    void SwitchSeason(SeasonAccountState& state, uint32_t newSeasonId) const noexcept;

    static int64_t GoldRewardForMilestone(uint16_t tier, bool premiumTrack) noexcept;
    SeasonProgressSyncPayload BuildSyncPayload(const SeasonAccountState& state, int64_t accountId) const;
    static std::string FormatSeasonId(uint32_t seasonId);

private:
    static SeasonDelta ApplyPointsInternal(SeasonAccountState& state,
                                           int64_t points,
                                           int64_t pointsPerTier,
                                           uint16_t maxTier) noexcept;
    static ClaimError ValidateClaimEligibility(const SeasonAccountState& state,
                                               uint32_t seasonId,
                                               uint16_t tier,
                                               bool premiumTrack,
                                               uint16_t maxTier) noexcept;

    int64_t pointsPerTier_;
    uint16_t maxTier_;
};

} // namespace wydm
