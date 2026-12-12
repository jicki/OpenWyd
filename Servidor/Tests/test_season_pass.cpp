#include "test_runner.h"

#include "WydM/SeasonConfig.h"
#include "WydM/SeasonPass.h"
#include "WydM/SessionRegistry.h"
#include "WydM/SidecarClient.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string RepoPath(const char* relative) {
#ifdef OPENWYD_REPO_ROOT
    return (std::filesystem::path(OPENWYD_REPO_ROOT) / relative).string();
#else
    return relative;
#endif
}

struct ScopedTempSeasonFile {
    std::filesystem::path path;

    ScopedTempSeasonFile(const std::string& filename, const std::string& content) {
        std::filesystem::path dir = "/tmp/opencode";
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec)) {
            dir = std::filesystem::temp_directory_path(ec);
        }
        path = dir / filename;
        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        ofs << content;
    }

    ~ScopedTempSeasonFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

struct ScopedActiveSeasonConfig {
    explicit ScopedActiveSeasonConfig(wydm::SeasonConfig cfg) {
        wydm::SetActiveSeasonConfig(std::move(cfg));
    }
    ~ScopedActiveSeasonConfig() {
        wydm::ResetActiveSeasonConfig();
    }
};

class StubSeasonTransport final : public wydm::ISidecarTransport {
public:
    mutable std::mutex mu;
    int statusCode = 200;
    std::vector<int> statusSequence;
    size_t seqIndex = 0;
    std::string responseBody = R"({"status":"ok"})";
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        std::lock_guard<std::mutex> lock(mu);
        requests.push_back(req);
        int code = statusCode;
        if (seqIndex < statusSequence.size()) {
            code = statusSequence[seqIndex++];
        }
        return wydm::SidecarHttpResponse{code, responseBody, ""};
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

TEST_CASE(season_config_loads_shipped_json_and_validates_strictly) {
    const std::string path = RepoPath("Servidor/Data/TMSrv/Config/wydm_seasons.json");
    auto loaded = wydm::SeasonConfig::LoadFromJsonFile(path);
    EXPECT_TRUE(loaded.has_value());
    if (!loaded.has_value()) {
        return;
    }

    EXPECT_EQ(loaded->seasonId, static_cast<uint32_t>(1));
    EXPECT_FALSE(loaded->name.empty());
    EXPECT_EQ(loaded->pointsPerTier, static_cast<int64_t>(100));
    EXPECT_EQ(loaded->maxTier, static_cast<uint16_t>(60));
    EXPECT_GT(loaded->weeklyPointsCap, 0);

    const wydm::SeasonMissionType allMissions[] = {
        wydm::SeasonMissionType::MobKill,
        wydm::SeasonMissionType::BossKill,
        wydm::SeasonMissionType::DungeonClear,
        wydm::SeasonMissionType::PvpKill,
        wydm::SeasonMissionType::EnhanceAttempt,
    };
    for (auto mt : allMissions) {
        const auto* rule = loaded->MissionRule(mt);
        EXPECT_TRUE(rule != nullptr);
        if (rule != nullptr) {
            EXPECT_GT(rule->pointsPerEvent, 0);
            EXPECT_GT(rule->dailyCap, 0);
        }
    }

    const auto* freeT1 = loaded->RewardFor(1, false);
    const auto* premT1 = loaded->RewardFor(1, true);
    EXPECT_TRUE(freeT1 != nullptr);
    EXPECT_TRUE(premT1 != nullptr);
    if (freeT1 != nullptr && premT1 != nullptr) {
        EXPECT_GT(freeT1->gold, 0);
        EXPECT_GT(freeT1->itemIndex, 0);
        EXPECT_GT(freeT1->itemCount, 0);
        EXPECT_GT(premT1->gold, 0);
        EXPECT_GT(premT1->itemIndex, 0);
        EXPECT_GT(premT1->itemCount, 0);
    }

    // Missing file returns nullopt; LoadOrDefault falls back to Defaults().
    const std::string missingPath = "/tmp/opencode/nonexistent_wydm_seasons_99999.json";
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonFile(missingPath).has_value());
    const wydm::SeasonConfig fbMissing = wydm::SeasonConfig::LoadOrDefault(missingPath);
    EXPECT_EQ(fbMissing.seasonId, wydm::SeasonConfig::Defaults().seasonId);

    // Malformed / empty / non-object JSON rejected.
    {
        ScopedTempSeasonFile f("wydm_season_bad.json", "{ invalid");
        EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString("").has_value());
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString("[]").has_value());

    // Strict validation failures.
    // 1. seasonId == 0
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 0, "name": "S0", "pointsPerTier": 100, "maxTier": 60,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":100}],
        "rewards": [{"tier":1,"free":{"gold":100,"itemIndex":0,"itemCount":0},"premium":{"gold":200,"itemIndex":0,"itemCount":0}}]
    })").has_value());

    // 2. maxTier > 60
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 1, "name": "S1", "pointsPerTier": 100, "maxTier": 61,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":100}],
        "rewards": []
    })").has_value());

    // 3. itemIndex > 0 with itemCount == 0
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 1, "name": "S1", "pointsPerTier": 100, "maxTier": 60,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":100}],
        "rewards": [{"tier":1,"free":{"gold":100,"itemIndex":412,"itemCount":0},"premium":{"gold":200,"itemIndex":0,"itemCount":0}}]
    })").has_value());

    // 4. itemIndex >= 6500
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 1, "name": "S1", "pointsPerTier": 100, "maxTier": 60,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":100}],
        "rewards": [{"tier":1,"free":{"gold":100,"itemIndex":6500,"itemCount":1},"premium":{"gold":200,"itemIndex":0,"itemCount":0}}]
    })").has_value());

    // 5. negative gold, gold > MAX_COIN (2000000000), or negative dailyCap
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 1, "name": "S1", "pointsPerTier": 100, "maxTier": 60,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":-1}],
        "rewards": []
    })").has_value());
    EXPECT_FALSE(wydm::SeasonConfig::LoadFromJsonString(R"({
        "seasonId": 1, "name": "S1", "pointsPerTier": 100, "maxTier": 60,
        "missions": [{"type":"mob_kill","pointsPerEvent":10,"dailyCap":100}],
        "rewards": [{"tier":1,"free":{"gold":2000000001,"itemIndex":0,"itemCount":0},"premium":{"gold":200,"itemIndex":0,"itemCount":0}}]
    })").has_value());
    {
        wydm::SeasonConfig overflowGold = wydm::SeasonConfig::Defaults();
        overflowGold.tiers[0].free.gold = wydm::kMaxSeasonRewardGold + 1;
        EXPECT_FALSE(overflowGold.IsValid());
    }

    // 6. ActiveSeasonConfig ignores invalid replacement
    {
        ScopedActiveSeasonConfig guard(wydm::SeasonConfig::Defaults());
        wydm::SeasonConfig invalid = wydm::SeasonConfig::Defaults();
        invalid.seasonId = 0;
        wydm::SetActiveSeasonConfig(invalid);
        EXPECT_EQ(wydm::ActiveSeasonConfig().seasonId, static_cast<uint32_t>(1));

        wydm::SeasonConfig valid2 = wydm::SeasonConfig::Defaults();
        valid2.seasonId = 7;
        wydm::SetActiveSeasonConfig(valid2);
        EXPECT_EQ(wydm::ActiveSeasonConfig().seasonId, static_cast<uint32_t>(7));
    }
    EXPECT_EQ(wydm::ActiveSeasonConfig().seasonId, static_cast<uint32_t>(1));
}

TEST_CASE(season_pass_mission_event_bus_enforces_daily_and_weekly_caps_and_resets) {
    wydm::SeasonConfig cfg = wydm::SeasonConfig::Defaults();
    cfg.seasonId = 1;
    cfg.pointsPerTier = 100;
    cfg.maxTier = 60;
    cfg.weeklyPointsCap = 140;
    cfg.missions[static_cast<size_t>(wydm::SeasonMissionType::MobKill)] = {10, 25};
    cfg.missions[static_cast<size_t>(wydm::SeasonMissionType::BossKill)] = {50, 100};

    wydm::SeasonPassEngine engine(cfg);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;

    const int32_t day1 = 20799;
    const int32_t week1 = 2971;

    // MobKill daily cap = 25 (10 + 10 + 5 + 0).
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day1, cfg, nullptr, week1), 10);
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day1, cfg, nullptr, week1), 10);
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day1, cfg, nullptr, week1), 5);
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day1, cfg, nullptr, week1), 0);
    EXPECT_EQ(state.points, static_cast<int64_t>(25));

    // BossKill has its own independent daily cap (50 + 50 = 100, total 125 -> tier 1).
    wydm::SeasonDelta delta{};
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::BossKill, day1, cfg, &delta, week1), 50);
    EXPECT_EQ(delta.newTier, static_cast<uint16_t>(0));
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::BossKill, day1, cfg, &delta, week1), 50);
    EXPECT_TRUE(delta.applied);
    EXPECT_EQ(delta.previousTier, static_cast<uint16_t>(0));
    EXPECT_EQ(delta.newTier, static_cast<uint16_t>(1));
    EXPECT_EQ(state.points, static_cast<int64_t>(125));

    // New day in same week resets daily cap, but hits weeklyPointsCap=140 (remaining 15 -> 10 + 5 + 0).
    const int32_t day2 = day1 + 1;
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day2, cfg, nullptr, week1), 10);
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day2, cfg, nullptr, week1), 5);
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, day2, cfg, nullptr, week1), 0);
    EXPECT_EQ(state.points, static_cast<int64_t>(140));

    // New week resets weekly cap as well.
    const int32_t dayNextWeek = day1 + 7;
    const int32_t week2 = week1 + 1;
    EXPECT_EQ(engine.RecordMissionEvent(state, wydm::SeasonMissionType::MobKill, dayNextWeek, cfg, nullptr, week2), 10);
    EXPECT_EQ(state.points, static_cast<int64_t>(150));

    // Mismatched season state awards 0 points.
    wydm::SeasonAccountState wrongSeasonState{};
    wrongSeasonState.seasonId = 99;
    EXPECT_EQ(engine.RecordMissionEvent(wrongSeasonState, wydm::SeasonMissionType::MobKill, dayNextWeek, cfg, nullptr, week2), 0);
    EXPECT_EQ(wrongSeasonState.points, static_cast<int64_t>(0));
}

TEST_CASE(season_pass_claim_grants_item_and_rolls_back_bitmap_on_full_bag) {
    wydm::SeasonConfig cfg = wydm::SeasonConfig::Defaults();
    cfg.seasonId = 1;
    cfg.pointsPerTier = 100;
    cfg.maxTier = 60;
    cfg.tiers[0].free = wydm::SeasonRewardSpec{50000, 412, 2};
    cfg.tiers[0].premium = wydm::SeasonRewardSpec{100000, 413, 1};

    wydm::SeasonPassEngine engine(cfg);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;
    state.premiumUnlocked = true;
    engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::QuestComplete, 250}); // tier 2

    // 1. Inventory full during ClaimRewardWithItemGrant -> ErrInventoryFull, bitmap rolled back, no gold granted.
    int64_t goldGranted = 0;
    int goldCalls = 0;
    short grantedItemId = 0;
    int32_t grantedItemCount = 0;

    auto fullRes = engine.ClaimRewardWithItemGrant(
        state, 1, 1, /*premiumTrack=*/false, cfg,
        [](short, int32_t) -> bool { return false; },
        [&](int64_t gold) {
            ++goldCalls;
            goldGranted += gold;
        });
    EXPECT_FALSE(fullRes.ok);
    EXPECT_EQ(static_cast<int>(fullRes.error), static_cast<int>(wydm::ClaimError::ErrInventoryFull));
    EXPECT_EQ(state.freeClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(goldCalls, 0);
    EXPECT_EQ(goldGranted, static_cast<int64_t>(0));

    // 2. Inventory has free slot -> item + gold both granted, bitmap bit set.
    auto okRes = engine.ClaimRewardWithItemGrant(
        state, 1, 1, /*premiumTrack=*/false, cfg,
        [&](short itemId, int32_t count) -> bool {
            grantedItemId = itemId;
            grantedItemCount = count;
            return true;
        },
        [&](int64_t gold) {
            ++goldCalls;
            goldGranted += gold;
        });
    EXPECT_TRUE(okRes.ok);
    EXPECT_EQ(static_cast<int>(okRes.error), static_cast<int>(wydm::ClaimError::None));
    EXPECT_EQ(okRes.goldReward, static_cast<int64_t>(50000));
    EXPECT_EQ(okRes.itemIndex, static_cast<short>(412));
    EXPECT_EQ(okRes.itemCount, 2);
    EXPECT_EQ(grantedItemId, static_cast<short>(412));
    EXPECT_EQ(grantedItemCount, 2);
    EXPECT_EQ(goldCalls, 1);
    EXPECT_EQ(goldGranted, static_cast<int64_t>(50000));
    EXPECT_EQ(state.freeClaimedBitmap, uint64_t{1});

    // 3. Re-claim is rejected with ErrAlreadyClaimed without firing callbacks.
    auto dupRes = engine.ClaimRewardWithItemGrant(
        state, 1, 1, /*premiumTrack=*/false, cfg,
        [&](short, int32_t) -> bool {
            grantedItemCount = 999;
            return true;
        },
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_FALSE(dupRes.ok);
    EXPECT_EQ(static_cast<int>(dupRes.error), static_cast<int>(wydm::ClaimError::ErrAlreadyClaimed));
    EXPECT_EQ(grantedItemCount, 2);
    EXPECT_EQ(goldGranted, static_cast<int64_t>(50000));

    // 4. Sidecar-aware ClaimAndSyncReward: pre-check full bag avoids sidecar call & keeps bitmap clean.
    StubSeasonTransport transport;
    wydm::SidecarClient client(&transport);
    auto preFullRes = engine.ClaimAndSyncReward(
        state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &client,
        [](short, int32_t) -> bool { return false; },
        [](short, int32_t) -> bool { return true; },
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_FALSE(preFullRes.ok);
    EXPECT_EQ(static_cast<int>(preFullRes.error), static_cast<int>(wydm::ClaimError::ErrInventoryFull));
    EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(0));

    // 4b. Null grantItemFn fails pre-check BEFORE mutating bitmap or hitting sidecar.
    auto nullGrantRes = engine.ClaimAndSyncReward(
        state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &client,
        [](short, int32_t) -> bool { return true; },
        nullptr,
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_FALSE(nullGrantRes.ok);
    EXPECT_EQ(static_cast<int>(nullGrantRes.error), static_cast<int>(wydm::ClaimError::ErrInventoryFull));
    EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(0));

    // 5. Sidecar HTTP 500 -> rolls back bitmap and never grants item or gold.
    transport.statusCode = 500;
    int itemGrantCalls = 0;
    auto persistFailRes = engine.ClaimAndSyncReward(
        state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &client,
        [](short, int32_t) -> bool { return true; },
        [&](short, int32_t) -> bool {
            ++itemGrantCalls;
            return true;
        },
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_FALSE(persistFailRes.ok);
    EXPECT_EQ(static_cast<int>(persistFailRes.error), static_cast<int>(wydm::ClaimError::ErrPersistenceFailed));
    EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(itemGrantCalls, 0);
    EXPECT_EQ(goldGranted, static_cast<int64_t>(50000));

    // 6. Sidecar HTTP 200, but unexpected grantItemFn failure -> rolls back bitmap, skips gold, and resyncs rolled-back state.
    transport.statusCode = 200;
    const size_t reqCountBeforeRollback = transport.requests.size();
    auto lateFullRes = engine.ClaimAndSyncReward(
        state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &client,
        [](short, int32_t) -> bool { return true; },
        [](short, int32_t) -> bool { return false; },
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_FALSE(lateFullRes.ok);
    EXPECT_EQ(static_cast<int>(lateFullRes.error), static_cast<int>(wydm::ClaimError::ErrInventoryFull));
    EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(goldGranted, static_cast<int64_t>(50000));
    EXPECT_EQ(transport.requests.size(), reqCountBeforeRollback + 2);
    EXPECT_EQ(transport.requests.back().body.find("\"premium:1\""), std::string::npos);

    // 6b. Compensating sync failure queues async fallback retry instead of silently dropping rollback.
    {
        StubSeasonTransport compFailTransport;
        compFailTransport.statusSequence = {200, 500, 200};
        {
            wydm::SidecarClient compClient(&compFailTransport);
            auto compFailRes = engine.ClaimAndSyncReward(
                state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &compClient,
                [](short, int32_t) -> bool { return true; },
                [](short, int32_t) -> bool { return false; },
                [&](int64_t gold) { goldGranted += gold; });
            EXPECT_FALSE(compFailRes.ok);
            EXPECT_EQ(static_cast<int>(compFailRes.error), static_cast<int>(wydm::ClaimError::ErrInventoryFull));
            EXPECT_EQ(state.premiumClaimedBitmap, static_cast<uint64_t>(0));
            EXPECT_EQ(goldGranted, static_cast<int64_t>(50000));
        } // ~SidecarClient joins async dispatcher so fallback retry completes deterministically.
        EXPECT_EQ(compFailTransport.requests.size(), static_cast<size_t>(3));
        EXPECT_EQ(compFailTransport.requests[2].body.find("\"premium:1\""), std::string::npos);
    }

    // 7. Sidecar HTTP 200 -> persists and grants premium item + gold cleanly.
    auto syncOkRes = engine.ClaimAndSyncReward(
        state, 1, 1, /*premiumTrack=*/true, cfg, 7001, &client,
        [](short, int32_t) -> bool { return true; },
        [&](short itemId, int32_t count) -> bool {
            ++itemGrantCalls;
            grantedItemId = itemId;
            grantedItemCount = count;
            return true;
        },
        [&](int64_t gold) { goldGranted += gold; });
    EXPECT_TRUE(syncOkRes.ok);
    EXPECT_EQ(itemGrantCalls, 1);
    EXPECT_EQ(grantedItemId, static_cast<short>(413));
    EXPECT_EQ(grantedItemCount, 1);
    EXPECT_EQ(goldGranted, static_cast<int64_t>(150000));
    EXPECT_EQ(state.premiumClaimedBitmap, uint64_t{1});
}

TEST_CASE(season_pass_dynamic_season_switch_from_sidecar_and_config) {
    // 1. Default sidecar response ("default": true) does not overwrite local JSON config.
    StubSeasonTransport defaultTransport;
    defaultTransport.responseBody =
        R"({"season_id":1,"name":"Season 1","active":true,"default":true,"config_json":{"max_tier":60,"points_per_tier":100}})";
    wydm::SidecarClient defaultClient(&defaultTransport);
    auto defaultRes = defaultClient.GetActiveSeason();
    EXPECT_TRUE(defaultRes.ok);
    EXPECT_TRUE(defaultRes.season.isDefault);
    EXPECT_EQ(defaultTransport.requests.size(), static_cast<size_t>(1));
    EXPECT_EQ(defaultTransport.requests[0].method, std::string("GET"));
    EXPECT_EQ(defaultTransport.requests[0].path, std::string("/v1/seasons/active"));

    wydm::SeasonConfig localCfg = wydm::SeasonConfig::Defaults();
    localCfg.seasonId = 3;
    localCfg.name = "Local Season 3";
    EXPECT_FALSE(localCfg.ApplySidecarOverlay(defaultRes.season));
    EXPECT_EQ(localCfg.seasonId, static_cast<uint32_t>(3));

    // 2. Non-default active season from sidecar dynamically switches active season & tier rules.
    StubSeasonTransport activeTransport;
    activeTransport.responseBody =
        R"({"season_id":2,"name":"Season 2: Frozen Citadel","active":true,"default":false,"config_json":{"max_tier":50,"points_per_tier":150}})";
    wydm::SidecarClient activeClient(&activeTransport);
    auto activeRes = activeClient.GetActiveSeason();
    EXPECT_TRUE(activeRes.ok);
    EXPECT_FALSE(activeRes.season.isDefault);
    EXPECT_EQ(activeRes.season.seasonId, static_cast<uint32_t>(2));
    EXPECT_EQ(activeRes.season.name, std::string("Season 2: Frozen Citadel"));
    EXPECT_EQ(activeRes.season.pointsPerTier, static_cast<int64_t>(150));
    EXPECT_EQ(activeRes.season.maxTier, static_cast<uint16_t>(50));

    wydm::SeasonConfig dynamicCfg = wydm::SeasonConfig::Defaults();
    EXPECT_TRUE(dynamicCfg.ApplySidecarOverlay(activeRes.season));
    EXPECT_EQ(dynamicCfg.seasonId, static_cast<uint32_t>(2));
    EXPECT_EQ(dynamicCfg.pointsPerTier, static_cast<int64_t>(150));
    EXPECT_EQ(dynamicCfg.maxTier, static_cast<uint16_t>(50));

    // 3. Session registry seamlessly rolls over player state when active seasonId changes.
    wydm::PlayerSessionRegistry reg;
    auto& s1 = reg.SeasonStateFor(42, 1);
    wydm::SeasonConfig cfg1 = wydm::SeasonConfig::Defaults();
    wydm::SeasonPassEngine eng1(cfg1);
    EXPECT_GT(eng1.RecordMissionEvent(s1, wydm::SeasonMissionType::BossKill, 20799, cfg1), 0);
    EXPECT_GT(s1.points, 0);

    auto& s2 = reg.SeasonStateFor(42, dynamicCfg.seasonId);
    EXPECT_EQ(s2.seasonId, static_cast<uint32_t>(2));
    EXPECT_EQ(s2.points, static_cast<int64_t>(0));
    EXPECT_EQ(s2.tier, static_cast<uint16_t>(0));
    EXPECT_EQ(s2.freeClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_EQ(s2.missionDayKey, 0);
}

TEST_CASE(season_pass_mission_caps_roundtrip_across_sidecar_and_hydration) {
    wydm::SeasonConfig cfg = wydm::SeasonConfig::Defaults();
    cfg.seasonId = 1;
    cfg.pointsPerTier = 100;
    cfg.maxTier = 60;
    cfg.weeklyPointsCap = 120;
    cfg.missions[static_cast<size_t>(wydm::SeasonMissionType::MobKill)] = {10, 20};
    cfg.missions[static_cast<size_t>(wydm::SeasonMissionType::BossKill)] = {50, 100};

    wydm::SeasonPassEngine engine(cfg);
    wydm::SeasonAccountState beforeRelog{};
    beforeRelog.seasonId = 1;

    const int32_t dayKey = 20799;
    const int32_t weekKey = 2971;

    // Hit MobKill daily cap (20) and award 1 BossKill (50) -> 70 total points.
    EXPECT_EQ(engine.RecordMissionEvent(beforeRelog, wydm::SeasonMissionType::MobKill, dayKey, cfg, nullptr, weekKey), 10);
    EXPECT_EQ(engine.RecordMissionEvent(beforeRelog, wydm::SeasonMissionType::MobKill, dayKey, cfg, nullptr, weekKey), 10);
    EXPECT_EQ(engine.RecordMissionEvent(beforeRelog, wydm::SeasonMissionType::MobKill, dayKey, cfg, nullptr, weekKey), 0);
    EXPECT_EQ(engine.RecordMissionEvent(beforeRelog, wydm::SeasonMissionType::BossKill, dayKey, cfg, nullptr, weekKey), 50);
    EXPECT_EQ(beforeRelog.points, static_cast<int64_t>(70));

    // Serialize via SidecarClient::SyncSeasonProgress and verify mission_caps JSON payload.
    StubSeasonTransport syncTransport;
    wydm::SidecarClient syncClient(&syncTransport);
    auto syncPayload = engine.BuildSyncPayload(beforeRelog, 7001);
    auto syncRes = syncClient.SyncSeasonProgress(syncPayload);
    EXPECT_TRUE(syncRes.ok);
    EXPECT_EQ(syncTransport.requests.size(), static_cast<size_t>(1));
    const std::string& putBody = syncTransport.requests[0].body;
    EXPECT_NE(putBody.find("\"mission_caps\":{"), std::string::npos);
    EXPECT_NE(putBody.find("\"mission_day_key\":20799"), std::string::npos);
    EXPECT_NE(putBody.find("\"daily_mission_points\":[20,50,0,0,0]"), std::string::npos);
    EXPECT_NE(putBody.find("\"mission_week_key\":2971"), std::string::npos);
    EXPECT_NE(putBody.find("\"weekly_points_awarded\":70"), std::string::npos);

    // Simulate relogin: fresh SessionRegistry hydrates from GET /v1/sessions/resolve containing the same season_progress JSON.
    StubSeasonTransport resolveTransport;
    resolveTransport.responseBody =
        std::string(R"({"account_id":7001,"character_id":8001,"presets":[],"pity_counter":0,"season_progress":{"season_id":"season-1",)") +
        putBody.substr(1) + "}";
    wydm::SidecarClient resolveClient(&resolveTransport);

    wydm::PlayerSessionRegistry relogReg;
    const uint64_t gen = relogReg.BeginPendingBind(/*conn=*/11, "HERO01", /*slot=*/0);
    auto resolved = resolveClient.ResolveSession(11, gen, "HERO01", 0, "season-1");
    EXPECT_TRUE(resolved.ok);
    EXPECT_TRUE(relogReg.ApplyHydratedSession(11, gen, resolved.data));

    auto& afterRelog = relogReg.SeasonStateFor(11, 1);
    EXPECT_EQ(afterRelog.points, static_cast<int64_t>(70));
    EXPECT_EQ(afterRelog.missionDayKey, dayKey);
    EXPECT_EQ(afterRelog.dailyMissionPoints[static_cast<size_t>(wydm::SeasonMissionType::MobKill)], 20);
    EXPECT_EQ(afterRelog.dailyMissionPoints[static_cast<size_t>(wydm::SeasonMissionType::BossKill)], 50);
    EXPECT_EQ(afterRelog.missionWeekKey, weekKey);
    EXPECT_EQ(afterRelog.weeklyPointsAwarded, 70);

    // Relogging on the SAME day MUST still block MobKill (already at dailyCap=20)
    // and enforce remaining weekly budget (120 - 70 = 50 -> 1 BossKill then 0).
    EXPECT_EQ(engine.RecordMissionEvent(afterRelog, wydm::SeasonMissionType::MobKill, dayKey, cfg, nullptr, weekKey), 0);
    EXPECT_EQ(engine.RecordMissionEvent(afterRelog, wydm::SeasonMissionType::BossKill, dayKey, cfg, nullptr, weekKey), 50);
    EXPECT_EQ(engine.RecordMissionEvent(afterRelog, wydm::SeasonMissionType::BossKill, dayKey, cfg, nullptr, weekKey), 0);
    EXPECT_EQ(afterRelog.points, static_cast<int64_t>(120));
}
