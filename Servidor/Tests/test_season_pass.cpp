#include "test_runner.h"

#include "WydM/SeasonPass.h"
#include "WydM/SidecarClient.h"

#include <string>
#include <vector>

namespace {

class StubSeasonTransport final : public wydm::ISidecarTransport {
public:
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        requests.push_back(req);
        return wydm::SidecarHttpResponse{200, R"({"status":"ok"})", ""};
    }
};

} // namespace

TEST_CASE(season_pass_events_accumulate_points_and_advance_tiers) {
    wydm::SeasonPassEngine engine(/*pointsPerTier=*/100, /*maxTier=*/50);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;

    auto d1 = engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::MobKill, 60});
    EXPECT_TRUE(d1.applied);
    EXPECT_EQ(state.points, static_cast<int64_t>(60));
    EXPECT_EQ(state.tier, static_cast<uint16_t>(0));

    auto d2 = engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::QuestComplete, 190});
    EXPECT_TRUE(d2.applied);
    EXPECT_EQ(d2.previousTier, static_cast<uint16_t>(0));
    EXPECT_EQ(d2.newTier, static_cast<uint16_t>(2));
    EXPECT_EQ(state.points, static_cast<int64_t>(250));
    EXPECT_EQ(state.tier, static_cast<uint16_t>(2));

    // Events tagged for a stale/different season must be ignored.
    auto stale = engine.ApplyEvent(state, wydm::SeasonEvent{99, wydm::SeasonEventType::MobKill, 500});
    EXPECT_FALSE(stale.applied);
    EXPECT_EQ(state.points, static_cast<int64_t>(250));
}

TEST_CASE(season_pass_claim_checks_premium_tier_and_idempotent_bitmap) {
    wydm::SeasonPassEngine engine(100, 50);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;
    engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::QuestComplete, 250}); // tier 2

    // Tier 3 not reached yet.
    auto tooHigh = engine.ClaimMilestone(state, 1, 3, /*premiumTrack=*/false);
    EXPECT_FALSE(tooHigh.ok);
    EXPECT_EQ(static_cast<int>(tooHigh.error), static_cast<int>(wydm::ClaimError::ErrTierNotReached));

    // Premium track without unlock -> ErrPremiumRequired.
    auto noPrem = engine.ClaimMilestone(state, 1, 1, /*premiumTrack=*/true);
    EXPECT_FALSE(noPrem.ok);
    EXPECT_EQ(static_cast<int>(noPrem.error), static_cast<int>(wydm::ClaimError::ErrPremiumRequired));

    // Free track tier 1 succeeds once, then second claim returns ErrAlreadyClaimed.
    auto freeOk = engine.ClaimMilestone(state, 1, 1, /*premiumTrack=*/false);
    EXPECT_TRUE(freeOk.ok);
    EXPECT_EQ(static_cast<int>(freeOk.error), static_cast<int>(wydm::ClaimError::None));

    auto freeDup = engine.ClaimMilestone(state, 1, 1, /*premiumTrack=*/false);
    EXPECT_FALSE(freeDup.ok);
    EXPECT_EQ(static_cast<int>(freeDup.error), static_cast<int>(wydm::ClaimError::ErrAlreadyClaimed));

    // Unlock premium -> premium tier 1 succeeds once, then duplicates fail.
    state.premiumUnlocked = true;
    auto premOk = engine.ClaimMilestone(state, 1, 1, /*premiumTrack=*/true);
    EXPECT_TRUE(premOk.ok);
    auto premDup = engine.ClaimMilestone(state, 1, 1, /*premiumTrack=*/true);
    EXPECT_FALSE(premDup.ok);
    EXPECT_EQ(static_cast<int>(premDup.error), static_cast<int>(wydm::ClaimError::ErrAlreadyClaimed));

    // Syncs cleanly to Phase 05 Go sidecar PUT /v1/seasons/{id}/progress.
    StubSeasonTransport stub;
    wydm::SidecarClient client(&stub);
    auto syncRes = client.SyncSeasonProgress(engine.BuildSyncPayload(state, 7001));
    EXPECT_TRUE(syncRes.ok);
    EXPECT_EQ(stub.requests.size(), static_cast<size_t>(1));
    EXPECT_EQ(stub.requests[0].method, std::string("PUT"));
    EXPECT_EQ(stub.requests[0].path, std::string("/v1/seasons/season-1/progress"));
    EXPECT_NE(stub.requests[0].body.find("\"free:1\""), std::string::npos);
    EXPECT_NE(stub.requests[0].body.find("\"premium:1\""), std::string::npos);
    EXPECT_NE(stub.requests[0].body.find("\"premium_unlocked\":true"), std::string::npos);
}

TEST_CASE(season_pass_strictly_isolates_state_across_season_rollover) {
    wydm::SeasonPassEngine engine(100, 50);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;
    state.premiumUnlocked = true;
    engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::QuestComplete, 350});
    EXPECT_TRUE(engine.ClaimMilestone(state, 1, 1, false).ok);
    EXPECT_TRUE(engine.ClaimMilestone(state, 1, 1, true).ok);

    // Wrong seasonId claim rejected before rollover.
    auto wrongSeason = engine.ClaimMilestone(state, 2, 1, false);
    EXPECT_FALSE(wrongSeason.ok);
    EXPECT_EQ(static_cast<int>(wrongSeason.error), static_cast<int>(wydm::ClaimError::ErrSeasonMismatch));

    // Rollover to season 2 resets points, tier, premium flag, and claimed bitmaps completely.
    engine.SwitchSeason(state, 2);
    EXPECT_EQ(state.seasonId, static_cast<uint32_t>(2));
    EXPECT_EQ(state.points, static_cast<int64_t>(0));
    EXPECT_EQ(state.tier, static_cast<uint16_t>(0));
    EXPECT_FALSE(state.premiumUnlocked);
    EXPECT_EQ(state.freeClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));

    // Season 1 events are now rejected, and fresh season 2 progress starts cleanly at 0.
    EXPECT_FALSE(engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::MobKill, 500}).applied);
    EXPECT_TRUE(engine.ApplyEvent(state, wydm::SeasonEvent{2, wydm::SeasonEventType::MobKill, 120}).applied);
    EXPECT_EQ(state.tier, static_cast<uint16_t>(1));
    EXPECT_TRUE(engine.ClaimMilestone(state, 2, 1, false).ok);
    EXPECT_EQ(static_cast<int>(engine.ClaimMilestone(state, 2, 1, true).error),
              static_cast<int>(wydm::ClaimError::ErrPremiumRequired));
}
