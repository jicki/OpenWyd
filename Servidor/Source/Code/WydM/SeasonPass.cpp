#include "WydM/SeasonPass.h"

#include <algorithm>

namespace wydm {

SeasonPassEngine::SeasonPassEngine(int64_t pointsPerTier, uint16_t maxTier)
    : pointsPerTier_(std::max<int64_t>(1, pointsPerTier)),
      maxTier_(std::min<uint16_t>(maxTier, kMaxSeasonPassTier)) {}

SeasonDelta SeasonPassEngine::ApplyEvent(SeasonAccountState& state, const SeasonEvent& ev) const noexcept {
    SeasonDelta delta{};
    if (ev.seasonId == 0 || ev.seasonId != state.seasonId || ev.points <= 0) {
        return delta;
    }

    delta.applied = true;
    delta.pointsAdded = ev.points;
    delta.previousTier = state.tier;

    state.points += ev.points;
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
