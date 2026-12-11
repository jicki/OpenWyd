#include "WydM/SeasonPass.h"

#include <algorithm>
#include <limits>

namespace wydm {

SeasonPassEngine::SeasonPassEngine(int64_t pointsPerTier, uint16_t maxTier)
    : pointsPerTier_(std::max<int64_t>(1, pointsPerTier)),
      maxTier_(std::min<uint16_t>(maxTier, kMaxSeasonPassTier)) {}

int64_t SeasonPassEngine::GoldRewardForMilestone(uint16_t tier, bool premiumTrack) noexcept {
    if (tier == 0 || tier > kMaxSeasonPassTier) {
        return 0;
    }
    const int64_t base = static_cast<int64_t>(tier) * 50000;
    return premiumTrack ? (base * 2) : base;
}

SeasonDelta SeasonPassEngine::ApplyEvent(SeasonAccountState& state, const SeasonEvent& ev) const noexcept {
    SeasonDelta delta{};
    if (ev.seasonId == 0 || ev.seasonId != state.seasonId || ev.points <= 0) {
        return delta;
    }

    delta.applied = true;
    delta.previousTier = state.tier;

    const int64_t maxVal = std::numeric_limits<int64_t>::max();
    if (state.points > maxVal - ev.points) {
        delta.pointsAdded = maxVal - state.points;
        state.points = maxVal;
    } else {
        delta.pointsAdded = ev.points;
        state.points += ev.points;
    }

    int64_t computedTier = state.points / pointsPerTier_;
    if (computedTier > static_cast<int64_t>(maxTier_)) {
        computedTier = static_cast<int64_t>(maxTier_);
    }
    state.tier = static_cast<uint16_t>(computedTier);
    delta.newTier = state.tier;
    return delta;
}

ClaimResult SeasonPassEngine::ClaimMilestone(SeasonAccountState& state,
                                             uint32_t seasonId,
                                             uint16_t tier,
                                             bool premiumTrack) const noexcept {
    ClaimResult res{};
    res.claimedTier = tier;
    res.premiumTrack = premiumTrack;

    if (seasonId == 0 || seasonId != state.seasonId) {
        res.error = ClaimError::ErrSeasonMismatch;
        return res;
    }
    if (tier == 0 || tier > maxTier_ || tier > kMaxSeasonPassTier) {
        res.error = ClaimError::ErrInvalidTier;
        return res;
    }
    if (tier > state.tier) {
        res.error = ClaimError::ErrTierNotReached;
        return res;
    }
    if (premiumTrack && !state.premiumUnlocked) {
        res.error = ClaimError::ErrPremiumRequired;
        return res;
    }

    const uint64_t mask = uint64_t{1} << (tier - 1);
    uint64_t& bitmap = premiumTrack ? state.premiumClaimedBitmap : state.freeClaimedBitmap;
    if ((bitmap & mask) != 0u) {
        res.error = ClaimError::ErrAlreadyClaimed;
        return res;
    }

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
