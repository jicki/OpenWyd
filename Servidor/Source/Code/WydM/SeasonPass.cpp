#include "WydM/SeasonPass.h"

#include <algorithm>
#include <limits>

namespace wydm {

static_assert(kSeasonMissionTypeCount == 5,
              "SeasonProgressSyncPayload/HydratedSessionData dailyMissionPoints assumes 5 mission types");

int32_t SeasonDayKeyFromEpoch(int64_t epochSec) noexcept {
    if (epochSec <= 0) {
        return 1;
    }
    return static_cast<int32_t>(epochSec / 86400);
}

int32_t SeasonWeekKeyFromEpoch(int64_t epochSec) noexcept {
    if (epochSec <= 0) {
        return 1;
    }
    // 1970-01-01 was Thursday; adding 3 days aligns week boundaries on Monday 00:00 UTC.
    return static_cast<int32_t>((epochSec + 3 * 86400) / (7 * 86400));
}

SeasonPassEngine::SeasonPassEngine(int64_t pointsPerTier, uint16_t maxTier)
    : pointsPerTier_(std::max<int64_t>(1, pointsPerTier)),
      maxTier_(std::min<uint16_t>(maxTier, kMaxSeasonPassTier)) {}

SeasonPassEngine::SeasonPassEngine(const SeasonConfig& config)
    : pointsPerTier_(std::max<int64_t>(1, config.pointsPerTier)),
      maxTier_(std::min<uint16_t>(config.maxTier, kMaxSeasonPassTier)) {}

int64_t SeasonPassEngine::GoldRewardForMilestone(uint16_t tier, bool premiumTrack) noexcept {
    if (tier == 0 || tier > kMaxSeasonPassTier) {
        return 0;
    }
    const int64_t base = static_cast<int64_t>(tier) * 50000;
    return premiumTrack ? (base * 2) : base;
}

SeasonDelta SeasonPassEngine::ApplyPointsInternal(SeasonAccountState& state,
                                                  int64_t points,
                                                  int64_t pointsPerTier,
                                                  uint16_t maxTier) noexcept {
    SeasonDelta delta{};
    if (points <= 0) {
        return delta;
    }

    const int64_t safePpt = std::max<int64_t>(1, pointsPerTier);
    const uint16_t safeMaxTier = std::min<uint16_t>(maxTier, kMaxSeasonPassTier);

    delta.applied = true;
    delta.previousTier = state.tier;

    const int64_t maxVal = std::numeric_limits<int64_t>::max();
    if (state.points > maxVal - points) {
        delta.pointsAdded = maxVal - state.points;
        state.points = maxVal;
    } else {
        delta.pointsAdded = points;
        state.points += points;
    }

    int64_t computedTier = state.points / safePpt;
    if (computedTier > static_cast<int64_t>(safeMaxTier)) {
        computedTier = static_cast<int64_t>(safeMaxTier);
    }
    state.tier = static_cast<uint16_t>(computedTier);
    delta.newTier = state.tier;
    return delta;
}

ClaimError SeasonPassEngine::ValidateClaimEligibility(const SeasonAccountState& state,
                                                      uint32_t seasonId,
                                                      uint16_t tier,
                                                      bool premiumTrack,
                                                      uint16_t maxTier) noexcept {
    if (seasonId == 0 || seasonId != state.seasonId) {
        return ClaimError::ErrSeasonMismatch;
    }
    if (tier == 0 || tier > maxTier || tier > kMaxSeasonPassTier) {
        return ClaimError::ErrInvalidTier;
    }
    if (tier > state.tier) {
        return ClaimError::ErrTierNotReached;
    }
    if (premiumTrack && !state.premiumUnlocked) {
        return ClaimError::ErrPremiumRequired;
    }

    const uint64_t mask = uint64_t{1} << (tier - 1);
    const uint64_t bitmap = premiumTrack ? state.premiumClaimedBitmap : state.freeClaimedBitmap;
    if ((bitmap & mask) != 0u) {
        return ClaimError::ErrAlreadyClaimed;
    }
    return ClaimError::None;
}

SeasonDelta SeasonPassEngine::ApplyEvent(SeasonAccountState& state, const SeasonEvent& ev) const noexcept {
    if (ev.seasonId == 0 || ev.seasonId != state.seasonId || ev.points <= 0) {
        return SeasonDelta{};
    }
    return ApplyPointsInternal(state, ev.points, pointsPerTier_, maxTier_);
}

int32_t SeasonPassEngine::RecordMissionEvent(SeasonAccountState& state,
                                             SeasonMissionType missionType,
                                             int32_t dayKey,
                                             const SeasonConfig& cfg,
                                             SeasonDelta* outDelta,
                                             int32_t weekKey) const noexcept {
    if (outDelta != nullptr) {
        *outDelta = SeasonDelta{};
    }
    if (!cfg.IsValid() || state.seasonId == 0 || state.seasonId != cfg.seasonId) {
        return 0;
    }

    const SeasonMissionRule* rule = cfg.MissionRule(missionType);
    if (rule == nullptr || rule->pointsPerEvent <= 0 || rule->dailyCap <= 0) {
        return 0;
    }

    if (dayKey != state.missionDayKey) {
        state.missionDayKey = dayKey;
        state.dailyMissionPoints.fill(0);
    }

    const size_t idx = static_cast<size_t>(missionType);
    const int32_t usedToday = std::max<int32_t>(0, state.dailyMissionPoints[idx]);
    const int32_t dailyRemaining = std::max<int32_t>(0, rule->dailyCap - usedToday);
    int32_t grant = std::min<int32_t>(rule->pointsPerEvent, dailyRemaining);

    if (cfg.weeklyPointsCap > 0 && weekKey > 0) {
        if (weekKey != state.missionWeekKey) {
            state.missionWeekKey = weekKey;
            state.weeklyPointsAwarded = 0;
        }
        const int32_t usedWeek = std::max<int32_t>(0, state.weeklyPointsAwarded);
        const int32_t weeklyRemaining = std::max<int32_t>(0, cfg.weeklyPointsCap - usedWeek);
        grant = std::min<int32_t>(grant, weeklyRemaining);
    }

    if (grant <= 0) {
        return 0;
    }

    SeasonDelta delta = ApplyPointsInternal(state, grant, cfg.pointsPerTier, cfg.maxTier);
    const int32_t actualAdded = static_cast<int32_t>(
        std::min<int64_t>(delta.pointsAdded, static_cast<int64_t>(std::numeric_limits<int32_t>::max())));
    if (actualAdded > 0) {
        state.dailyMissionPoints[idx] += actualAdded;
        if (cfg.weeklyPointsCap > 0 && weekKey > 0) {
            state.weeklyPointsAwarded += actualAdded;
        }
    }
    if (outDelta != nullptr) {
        *outDelta = delta;
    }
    return actualAdded;
}

ClaimResult SeasonPassEngine::ClaimMilestone(SeasonAccountState& state,
                                             uint32_t seasonId,
                                             uint16_t tier,
                                             bool premiumTrack) const noexcept {
    ClaimResult res{};
    res.claimedTier = tier;
    res.premiumTrack = premiumTrack;

    const ClaimError err = ValidateClaimEligibility(state, seasonId, tier, premiumTrack, maxTier_);
    if (err != ClaimError::None) {
        res.error = err;
        return res;
    }

    const uint64_t mask = uint64_t{1} << (tier - 1);
    uint64_t& bitmap = premiumTrack ? state.premiumClaimedBitmap : state.freeClaimedBitmap;
    bitmap |= mask;
    res.ok = true;
    res.error = ClaimError::None;
    res.goldReward = GoldRewardForMilestone(tier, premiumTrack);
    return res;
}

ClaimResult SeasonPassEngine::ClaimAndSyncMilestone(SeasonAccountState& state,
                                                    uint32_t seasonId,
                                                    uint16_t tier,
                                                    bool premiumTrack,
                                                    int64_t accountId,
                                                    SidecarClient* sidecar) const {
    const SeasonAccountState backup = state;
    ClaimResult res = ClaimMilestone(state, seasonId, tier, premiumTrack);
    if (!res.ok) {
        return res;
    }
    if (sidecar != nullptr && accountId > 0) {
        SidecarResult sr = sidecar->SyncSeasonProgress(BuildSyncPayload(state, accountId));
        if (!sr.ok) {
            state = backup;
            res.ok = false;
            res.error = ClaimError::ErrPersistenceFailed;
            res.goldReward = 0;
            return res;
        }
    }
    return res;
}

ClaimResult SeasonPassEngine::ClaimRewardWithItemGrant(SeasonAccountState& state,
                                                       uint32_t seasonId,
                                                       uint16_t tier,
                                                       bool premiumTrack,
                                                       const SeasonConfig& cfg,
                                                       const GrantItemFn& grantItemFn,
                                                       const GrantGoldFn& grantGoldFn) const {
    return ClaimAndSyncReward(state,
                              seasonId,
                              tier,
                              premiumTrack,
                              cfg,
                              /*accountId=*/0,
                              /*sidecar=*/nullptr,
                              /*canGrantItemFn=*/nullptr,
                              grantItemFn,
                              grantGoldFn);
}

ClaimResult SeasonPassEngine::ClaimAndSyncReward(SeasonAccountState& state,
                                                 uint32_t seasonId,
                                                 uint16_t tier,
                                                 bool premiumTrack,
                                                 const SeasonConfig& cfg,
                                                 int64_t accountId,
                                                 SidecarClient* sidecar,
                                                 const CanGrantItemFn& canGrantItemFn,
                                                 const GrantItemFn& grantItemFn,
                                                 const GrantGoldFn& grantGoldFn) const {
    ClaimResult res{};
    res.claimedTier = tier;
    res.premiumTrack = premiumTrack;

    if (!cfg.IsValid() || seasonId != cfg.seasonId) {
        res.error = ClaimError::ErrSeasonMismatch;
        return res;
    }

    const ClaimError err = ValidateClaimEligibility(state, seasonId, tier, premiumTrack, cfg.maxTier);
    if (err != ClaimError::None) {
        res.error = err;
        return res;
    }

    const SeasonRewardSpec* reward = cfg.RewardFor(tier, premiumTrack);
    const int64_t goldReward = reward != nullptr ? reward->gold : 0;
    const short itemIndex = reward != nullptr ? reward->itemIndex : 0;
    const int32_t itemCount = reward != nullptr ? reward->itemCount : 0;
    const bool hasItemReward = (itemIndex > 0 && itemCount > 0);

    // Pre-check item grant handler and inventory space before mutating bitmap or persisting to sidecar.
    if (hasItemReward) {
        if (!grantItemFn || (canGrantItemFn && !canGrantItemFn(itemIndex, itemCount))) {
            res.error = ClaimError::ErrInventoryFull;
            return res;
        }
    }

    const SeasonAccountState backup = state;
    const uint64_t mask = uint64_t{1} << (tier - 1);
    uint64_t& bitmap = premiumTrack ? state.premiumClaimedBitmap : state.freeClaimedBitmap;
    bitmap |= mask;

    const bool shouldSync = (sidecar != nullptr && accountId > 0);
    if (shouldSync) {
        SeasonPassEngine syncEngine(cfg);
        SidecarResult sr = sidecar->SyncSeasonProgress(syncEngine.BuildSyncPayload(state, accountId));
        if (!sr.ok) {
            state = backup;
            res.error = ClaimError::ErrPersistenceFailed;
            return res;
        }
    }

    if (hasItemReward) {
        if (!grantItemFn(itemIndex, itemCount)) {
            state = backup;
            if (shouldSync) {
                SeasonPassEngine syncEngine(cfg);
                SeasonProgressSyncPayload rollbackPayload = syncEngine.BuildSyncPayload(state, accountId);
                SidecarResult compRes = sidecar->SyncSeasonProgress(rollbackPayload);
                if (!compRes.ok) {
                    sidecar->SyncSeasonProgressAsync(std::move(rollbackPayload));
                }
            }
            res.error = ClaimError::ErrInventoryFull;
            return res;
        }
    }

    if (goldReward > 0 && grantGoldFn) {
        grantGoldFn(goldReward);
    }

    res.ok = true;
    res.error = ClaimError::None;
    res.goldReward = goldReward;
    res.itemIndex = itemIndex;
    res.itemCount = itemCount;
    return res;
}

void SeasonPassEngine::SwitchSeason(SeasonAccountState& state, uint32_t newSeasonId) const noexcept {
    state = SeasonAccountState{};
    state.seasonId = newSeasonId;
}

std::string SeasonPassEngine::FormatSeasonId(uint32_t seasonId) {
    return "season-" + std::to_string(seasonId);
}

SeasonProgressSyncPayload SeasonPassEngine::BuildSyncPayload(const SeasonAccountState& state,
                                                             int64_t accountId) const {
    SeasonProgressSyncPayload payload{};
    payload.seasonId = FormatSeasonId(state.seasonId);
    payload.accountId = accountId;
    payload.points = state.points;
    payload.tier = static_cast<int32_t>(state.tier);
    payload.premiumUnlocked = state.premiumUnlocked;
    payload.missionDayKey = state.missionDayKey;
    payload.dailyMissionPoints = state.dailyMissionPoints;
    payload.missionWeekKey = state.missionWeekKey;
    payload.weeklyPointsAwarded = state.weeklyPointsAwarded;

    for (uint16_t tier = 1; tier <= maxTier_ && tier <= kMaxSeasonPassTier; ++tier) {
        const uint64_t mask = uint64_t{1} << (tier - 1);
        if ((state.freeClaimedBitmap & mask) != 0u) {
            payload.claimedRewards.push_back("free:" + std::to_string(tier));
        }
        if ((state.premiumClaimedBitmap & mask) != 0u) {
            payload.claimedRewards.push_back("premium:" + std::to_string(tier));
        }
    }
    return payload;
}

} // namespace wydm
