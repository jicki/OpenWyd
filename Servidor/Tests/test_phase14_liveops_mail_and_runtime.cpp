#include "test_runner.h"

#include "Basedef.h"
#include "WydM/LiveOpsRuntime.h"
#include "WydM/SeasonConfig.h"
#include "WydM/SeasonPass.h"
#include "WydM/SidecarClient.h"
#include "WydM/WydMConfig.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace {

class StubLiveOpsTransport final : public wydm::ISidecarTransport {
public:
    struct CannedResponse {
        int statusCode = 200;
        std::string body;
        std::string error;
    };

    std::mutex mu;
    std::vector<wydm::SidecarHttpRequest> requests;
    std::vector<CannedResponse> responses;
    size_t nextIdx = 0;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        std::lock_guard<std::mutex> lock(mu);
        requests.push_back(req);
        if (nextIdx < responses.size()) {
            const auto& r = responses[nextIdx++];
            return wydm::SidecarHttpResponse{r.statusCode, r.body, r.error};
        }
        return wydm::SidecarHttpResponse{0, "", "connection refused"};
    }
};

} // namespace

TEST_CASE(phase14_msg_mail_action_wire_layout_180_bytes) {
    static_assert(sizeof(MSG_MailAction) == 180, "MSG_MailAction must be 180 bytes");
    EXPECT_EQ(static_cast<uint16_t>(_MSG_MailAction), static_cast<uint16_t>(0x410Au));
    EXPECT_EQ(wydm::kOpMailAction, static_cast<uint16_t>(0x410Au));
    EXPECT_EQ(sizeof(MSG_MailAction), static_cast<size_t>(180u));
    EXPECT_EQ(offsetof(MSG_MailAction, Action), static_cast<size_t>(12u));
    EXPECT_EQ(offsetof(MSG_MailAction, Status), static_cast<size_t>(13u));
    EXPECT_EQ(offsetof(MSG_MailAction, UnreadCount), static_cast<size_t>(14u));
    EXPECT_EQ(offsetof(MSG_MailAction, MailId), static_cast<size_t>(16u));
    EXPECT_EQ(offsetof(MSG_MailAction, RewardExp), static_cast<size_t>(20u));
    EXPECT_EQ(offsetof(MSG_MailAction, RewardGold), static_cast<size_t>(24u));
    EXPECT_EQ(offsetof(MSG_MailAction, RewardItemId), static_cast<size_t>(28u));
    EXPECT_EQ(offsetof(MSG_MailAction, RewardItemQty), static_cast<size_t>(30u));
    EXPECT_EQ(offsetof(MSG_MailAction, Flags), static_cast<size_t>(32u));
    EXPECT_EQ(offsetof(MSG_MailAction, Index), static_cast<size_t>(33u));
    EXPECT_EQ(offsetof(MSG_MailAction, Total), static_cast<size_t>(34u));
    EXPECT_EQ(offsetof(MSG_MailAction, Reserved), static_cast<size_t>(35u));
    EXPECT_EQ(offsetof(MSG_MailAction, TitleUtf8), static_cast<size_t>(36u));
    EXPECT_EQ(offsetof(MSG_MailAction, BodyUtf8), static_cast<size_t>(84u));
}

TEST_CASE(phase14_runtime_config_fetch_parse_and_outage_resilience) {
    wydm::ResetActiveSeasonConfig();
    wydm::LiveOpsRuntime runtime;
    EXPECT_EQ(runtime.ConfigVersion(), static_cast<int64_t>(0));
    EXPECT_TRUE(runtime.ExpMultiplier() == 1.0f);
    EXPECT_TRUE(runtime.DropMultiplier() == 1.0f);

    StubLiveOpsTransport transport;
    transport.responses = {
        {200,
         R"({"config_version":5,"active_season":{"season_id":3,"name":"Season 3","active":true,"config_json":{"points_per_tier":250,"max_tier":40}},"exp_multiplier":2.5,"drop_multiplier":2,"marquee_announcements":[{"id":11,"title":"Event","body":"Double EXP live!","category":"marquee","priority":10,"updated_at":"2026-12-13T10:00:00Z"}]})",
         ""},
        {0, "", "network unreachable"},
    };

    wydm::SidecarClient client(&transport);
    auto res1 = client.FetchLiveOpsRuntimeConfig();
    EXPECT_TRUE(res1.ok);
    EXPECT_EQ(res1.statusCode, 200);
    EXPECT_EQ(res1.config.configVersion, static_cast<int64_t>(5));
    EXPECT_TRUE(res1.config.hasActiveSeason);
    EXPECT_EQ(res1.config.activeSeason.seasonId, static_cast<uint32_t>(3u));
    EXPECT_EQ(res1.config.activeSeason.pointsPerTier, static_cast<int64_t>(250));
    EXPECT_EQ(res1.config.activeSeason.maxTier, static_cast<uint16_t>(40u));
    EXPECT_TRUE(res1.config.expMultiplier == 2.5f);
    EXPECT_TRUE(res1.config.dropMultiplier == 2.0f);
    EXPECT_EQ(res1.config.marqueeAnnouncements.size(), static_cast<size_t>(1u));
    EXPECT_EQ(res1.config.marqueeAnnouncements[0].id, static_cast<int64_t>(11));

    auto outcome1 = runtime.ApplyRuntimeConfig(res1.config, true);
    EXPECT_TRUE(outcome1.versionChanged);
    EXPECT_TRUE(outcome1.seasonUpdated);
    EXPECT_EQ(outcome1.newMarquees.size(), static_cast<size_t>(1u));
    EXPECT_EQ(runtime.ConfigVersion(), static_cast<int64_t>(5));
    EXPECT_TRUE(runtime.ExpMultiplier() == 2.5f);
    EXPECT_TRUE(runtime.DropMultiplier() == 2.0f);
    EXPECT_EQ(wydm::ActiveSeasonConfig().seasonId, static_cast<uint32_t>(3u));
    EXPECT_EQ(wydm::ActiveSeasonConfig().pointsPerTier, static_cast<int64_t>(250));

    // Re-applying same marquee does not re-emit duplicate broadcast
    auto outcomeRepeat = runtime.ApplyRuntimeConfig(res1.config, true);
    EXPECT_EQ(outcomeRepeat.newMarquees.size(), static_cast<size_t>(0u));

    // Outage preserves prior runtime config values
    auto res2 = client.FetchLiveOpsRuntimeConfig();
    EXPECT_FALSE(res2.ok);
    EXPECT_EQ(runtime.ConfigVersion(), static_cast<int64_t>(5));
    EXPECT_TRUE(runtime.ExpMultiplier() == 2.5f);
    EXPECT_TRUE(runtime.DropMultiplier() == 2.0f);

    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(2u));
    EXPECT_EQ(transport.requests[0].path, std::string("/internal/wydm/liveops/runtime-config"));
    wydm::ResetActiveSeasonConfig();
}

TEST_CASE(phase14_liveops_scale_exp_and_drop_rate_clamping) {
    EXPECT_TRUE(wydm::LiveOpsRuntime::ClampMultiplier(0.2f) == 1.0f);
    EXPECT_TRUE(wydm::LiveOpsRuntime::ClampMultiplier(-5.0f) == 1.0f);
    EXPECT_TRUE(wydm::LiveOpsRuntime::ClampMultiplier(9.5f) == 5.0f);
    EXPECT_TRUE(wydm::LiveOpsRuntime::ClampMultiplier(std::numeric_limits<float>::quiet_NaN()) == 1.0f);
    EXPECT_TRUE(wydm::LiveOpsRuntime::ClampMultiplier(std::numeric_limits<float>::infinity()) == 1.0f);

    wydm::LiveOpsRuntime runtime;
    wydm::LiveOpsRuntimePayload payload{};
    payload.configVersion = 2;
    payload.expMultiplier = 7.5f;   // clamps to 5.0f
    payload.dropMultiplier = 2.0f;
    runtime.ApplyRuntimeConfig(payload, false);

    EXPECT_TRUE(runtime.ExpMultiplier() == 5.0f);
    EXPECT_TRUE(runtime.DropMultiplier() == 2.0f);

    // Base exp already multiplied by DOUBLEMODE (e.g. 200 * 2 = 400) -> 400 * 5 = 2000
    EXPECT_EQ(runtime.ScaleExp(400), static_cast<int64_t>(2000));
    EXPECT_EQ(runtime.ScaleExp(0), static_cast<int64_t>(0));

    // Drop rate: 100 / 2.0 = 50, and small positive rate clamps to >= 1
    EXPECT_EQ(runtime.ScaleDropRate(100), 50);
    EXPECT_EQ(runtime.ScaleDropRate(1), 1);
    EXPECT_EQ(runtime.ScaleDropRate(0), 0);
}

TEST_CASE(phase14_sidecar_mail_list_read_claim_inventory_full_conflict_and_delete) {
    StubLiveOpsTransport transport;
    transport.responses = {
        // ListMails
        {200,
         R"({"character_id":1001,"unread_count":1,"mails":[{"mail_id":7,"scope":"character","sender_name":"GM","title":"Welcome","body":"Enjoy gift","read":false,"claimed":false,"has_attachment":true,"reward_exp":1000,"reward_gold":5000,"reward_item_id":413,"reward_item_qty":2}]})",
         ""},
        // MarkMailRead
        {200, R"({"ok":true,"mail_id":7,"character_id":1001})", ""},
        // ClaimMail with 0 slots -> 422 INVENTORY_FULL
        {422,
         R"({"ok":false,"already_claimed":false,"error_code":"INVENTORY_FULL","reward_exp":0,"reward_gold":0,"reward_item_id":0,"reward_item_qty":0})",
         ""},
        // ClaimMail with 2 slots -> 200 OK
        {200,
         R"({"ok":true,"mail_id":7,"character_id":1001,"already_claimed":false,"reward_exp":1000,"reward_gold":5000,"reward_item_id":413,"reward_item_qty":2})",
         ""},
        // ClaimMail replay -> 409 ALREADY_CLAIMED
        {409,
         R"({"ok":false,"already_claimed":true,"error_code":"ALREADY_CLAIMED","reward_exp":0,"reward_gold":0,"reward_item_id":0,"reward_item_qty":0})",
         ""},
        // DeleteMail
        {200, R"({"ok":true,"mail_id":7,"character_id":1001})", ""},
    };

    wydm::SidecarClient client(&transport);

    auto listRes = client.ListMails(1001);
    EXPECT_TRUE(listRes.ok);
    EXPECT_EQ(listRes.unreadCount, static_cast<uint16_t>(1u));
    EXPECT_EQ(listRes.mails.size(), static_cast<size_t>(1u));
    EXPECT_EQ(listRes.mails[0].mailId, static_cast<uint32_t>(7u));
    EXPECT_TRUE(listRes.mails[0].hasAttachment);
    EXPECT_EQ(listRes.mails[0].rewardItemId, static_cast<uint16_t>(413u));

    auto readRes = client.MarkMailRead(1001, 7);
    EXPECT_TRUE(readRes.ok);

    auto fullRes = client.ClaimMail(1001, 7, 0);
    EXPECT_FALSE(fullRes.ok);
    EXPECT_TRUE(fullRes.inventoryFull);
    EXPECT_FALSE(fullRes.duplicateConflict);
    EXPECT_EQ(fullRes.statusCode, 422);
    EXPECT_EQ(fullRes.rewardExp, static_cast<uint32_t>(0u));
    EXPECT_EQ(fullRes.rewardGold, static_cast<uint32_t>(0u));
    EXPECT_EQ(fullRes.rewardItemId, static_cast<uint16_t>(0u));

    auto okRes = client.ClaimMail(1001, 7, 2);
    EXPECT_TRUE(okRes.ok);
    EXPECT_FALSE(okRes.inventoryFull);
    EXPECT_FALSE(okRes.duplicateConflict);
    EXPECT_EQ(okRes.rewardExp, static_cast<uint32_t>(1000u));
    EXPECT_EQ(okRes.rewardGold, static_cast<uint32_t>(5000u));
    EXPECT_EQ(okRes.rewardItemId, static_cast<uint16_t>(413u));
    EXPECT_EQ(okRes.rewardItemQty, static_cast<uint16_t>(2u));

    auto dupRes = client.ClaimMail(1001, 7, 2);
    EXPECT_FALSE(dupRes.ok);
    EXPECT_TRUE(dupRes.duplicateConflict);
    EXPECT_FALSE(dupRes.inventoryFull);
    EXPECT_EQ(dupRes.statusCode, 409);
    EXPECT_EQ(dupRes.rewardExp, static_cast<uint32_t>(0u));
    EXPECT_EQ(dupRes.rewardGold, static_cast<uint32_t>(0u));

    // Verify ApplyMailClaimReward grants only on 200 OK
    uint64_t totalExp = 0;
    uint32_t totalGold = 0;
    int items = 0;
    EXPECT_FALSE(wydm::ApplyMailClaimReward(
        fullRes,
        [&](uint32_t e) { totalExp += e; },
        [&](uint32_t g) { totalGold += g; },
        [&](uint16_t, uint16_t) { ++items; }));
    EXPECT_FALSE(wydm::ApplyMailClaimReward(
        dupRes,
        [&](uint32_t e) { totalExp += e; },
        [&](uint32_t g) { totalGold += g; },
        [&](uint16_t, uint16_t) { ++items; }));
    EXPECT_TRUE(wydm::ApplyMailClaimReward(
        okRes,
        [&](uint32_t e) { totalExp += e; },
        [&](uint32_t g) { totalGold += g; },
        [&](uint16_t, uint16_t) { ++items; }));
    EXPECT_EQ(totalExp, static_cast<uint64_t>(1000u));
    EXPECT_EQ(totalGold, static_cast<uint32_t>(5000u));
    EXPECT_EQ(items, 1);

    auto delRes = client.DeleteMail(1001, 7);
    EXPECT_TRUE(delRes.ok);

    // Check request bodies & paths
    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(6u));
    EXPECT_EQ(transport.requests[0].path, std::string("/internal/wydm/liveops/mail/1001"));
    EXPECT_EQ(transport.requests[1].path, std::string("/internal/wydm/liveops/mail/1001/read"));
    EXPECT_EQ(transport.requests[2].path, std::string("/internal/wydm/liveops/mail/1001/claim"));
    EXPECT_TRUE(transport.requests[2].body.find("\"free_carry_slots\":0") != std::string::npos);
    EXPECT_TRUE(transport.requests[3].body.find("\"free_carry_slots\":2") != std::string::npos);
    EXPECT_EQ(transport.requests[5].path, std::string("/internal/wydm/liveops/mail/1001/delete"));
}

TEST_CASE(phase14_season_hot_swap_resets_online_session_state) {
    wydm::ResetActiveSeasonConfig();
    wydm::SeasonAccountState sessionState{};
    sessionState.seasonId = 1;
    sessionState.points = 450;
    sessionState.tier = 4;
    sessionState.freeClaimedBitmap = 0x0Fu;
    uint32_t sessionSeasonId = 1;

    // Hot-swap global active season from 1 -> 2
    wydm::LiveOpsRuntime runtime;
    wydm::LiveOpsRuntimePayload payload{};
    payload.configVersion = 10;
    payload.hasActiveSeason = true;
    payload.activeSeason.seasonId = 2;
    payload.activeSeason.name = "Season 2";
    payload.activeSeason.active = true;
    payload.activeSeason.pointsPerTier = 200;
    payload.activeSeason.maxTier = 50;
    auto outcome = runtime.ApplyRuntimeConfig(payload, true);
    EXPECT_TRUE(outcome.seasonUpdated);
    EXPECT_EQ(wydm::ActiveSeasonConfig().seasonId, static_cast<uint32_t>(2u));

    const bool swapped = wydm::LiveOpsRuntime::ApplySeasonHotSwapIfChanged(
        sessionSeasonId, sessionState, wydm::ActiveSeasonConfig().seasonId);
    EXPECT_TRUE(swapped);
    EXPECT_EQ(sessionSeasonId, static_cast<uint32_t>(2u));
    EXPECT_EQ(sessionState.seasonId, static_cast<uint32_t>(2u));
    EXPECT_EQ(sessionState.points, static_cast<int64_t>(0));
    EXPECT_EQ(sessionState.tier, static_cast<uint16_t>(0u));
    EXPECT_EQ(sessionState.freeClaimedBitmap, static_cast<uint64_t>(0u));

    // Calling again with same season is a no-op
    EXPECT_FALSE(wydm::LiveOpsRuntime::ApplySeasonHotSwapIfChanged(
        sessionSeasonId, sessionState, wydm::ActiveSeasonConfig().seasonId));

    wydm::ResetActiveSeasonConfig();
}
