#include "test_runner.h"

#include "Basedef.h"
#include "WydM/SidecarClient.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace {

class StubQuestTransport final : public wydm::ISidecarTransport {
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
        return wydm::SidecarHttpResponse{500, "", "no canned response"};
    }
};

} // namespace

TEST_CASE(phase13_msg_quest_progress_wire_layout_stability) {
    EXPECT_EQ(static_cast<uint16_t>(_MSG_QuestProgress), static_cast<uint16_t>(0x4109u));
    EXPECT_EQ(sizeof(MSG_QuestProgress), static_cast<size_t>(100u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, Action), static_cast<size_t>(12u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, Status), static_cast<size_t>(13u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, QuestId), static_cast<size_t>(14u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, Progress), static_cast<size_t>(16u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, TargetCount), static_cast<size_t>(18u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, TargetX), static_cast<size_t>(20u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, TargetY), static_cast<size_t>(22u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, ObjectiveType), static_cast<size_t>(24u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, WarpAllowed), static_cast<size_t>(25u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, Param), static_cast<size_t>(26u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, RewardExp), static_cast<size_t>(28u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, RewardGold), static_cast<size_t>(32u));
    EXPECT_EQ(offsetof(MSG_QuestProgress, TitleUtf8), static_cast<size_t>(36u));
}

TEST_CASE(phase13_sidecar_quest_get_event_claim_and_warp_roundtrip) {
    StubQuestTransport transport;
    transport.responses = {
        {200,
         R"({"character_id":42,"completed_count":0,"active_quest":{"quest_id":1,"title_zh":"Armia Intro","objective_type":"talk_npc","objective_type_code":0,"status":"in_progress","status_code":0,"progress_count":0,"target_count":1,"target_x":2112,"target_y":2100,"warp_allowed":false,"reward_exp":500,"reward_gold":2000,"reward_item_id":400,"reward_item_qty":10}})",
         ""},
        {200,
         R"({"character_id":42,"advanced":true,"completed_count":0,"active_quest":{"quest_id":1,"title_zh":"Armia Intro","objective_type":"talk_npc","objective_type_code":0,"status":"completed","status_code":1,"progress_count":1,"target_count":1,"target_x":2112,"target_y":2100,"warp_allowed":false,"reward_exp":500,"reward_gold":2000,"reward_item_id":400,"reward_item_qty":10}})",
         ""},
        {200,
         R"({"status":"claimed","already_claimed":false,"quest_id":1,"reward_exp":500,"reward_gold":2000,"reward_item_id":400,"reward_item_qty":10,"next_quest":{"quest_id":2,"title_zh":"Hunt Slimes","objective_type":"kill_mob","objective_type_code":1,"status":"in_progress","status_code":0,"progress_count":0,"target_count":5,"target_x":2145,"target_y":2092,"warp_allowed":false,"reward_exp":1200,"reward_gold":4000,"reward_item_id":400,"reward_item_qty":15}})",
         ""},
        {403, R"({"error":"quest warp forbidden"})", ""},
        {200, R"({"status":"ok","quest_id":6,"target_x":2210,"target_y":2040})", ""},
    };

    wydm::SidecarClient client(&transport);

    auto getRes = client.GetQuestState(42);
    EXPECT_TRUE(getRes.ok);
    EXPECT_TRUE(getRes.state.hasActive);
    EXPECT_EQ(getRes.state.questId, 1);
    EXPECT_EQ(getRes.state.targetCount, 1);
    EXPECT_EQ(getRes.state.targetX, 2112);
    EXPECT_EQ(getRes.state.targetY, 2100);
    EXPECT_FALSE(getRes.state.warpAllowed);

    auto evRes = client.PostQuestEvent(42, "npc_interact", 1, 0);
    EXPECT_TRUE(evRes.ok);
    EXPECT_TRUE(evRes.advanced);
    EXPECT_EQ(evRes.state.statusCode, static_cast<uint8_t>(1u));
    EXPECT_EQ(evRes.state.progressCount, 1);

    auto claimRes = client.ClaimQuestReward(42, 1);
    EXPECT_TRUE(claimRes.ok);
    EXPECT_FALSE(claimRes.alreadyClaimed);
    EXPECT_EQ(claimRes.rewardExp, static_cast<uint32_t>(500u));
    EXPECT_EQ(claimRes.rewardGold, static_cast<uint32_t>(2000u));
    EXPECT_EQ(claimRes.rewardItemId, static_cast<uint16_t>(400u));
    EXPECT_EQ(claimRes.rewardItemQty, static_cast<uint16_t>(10u));
    EXPECT_TRUE(claimRes.nextQuest.hasActive);
    EXPECT_EQ(claimRes.nextQuest.questId, 2);

    auto warpDenied = client.RequestQuestWarp(42, 1);
    EXPECT_FALSE(warpDenied.ok);
    EXPECT_TRUE(warpDenied.forbidden);

    auto warpOk = client.RequestQuestWarp(42, 6);
    EXPECT_TRUE(warpOk.ok);
    EXPECT_FALSE(warpOk.forbidden);
    EXPECT_EQ(warpOk.targetX, 2210);
    EXPECT_EQ(warpOk.targetY, 2040);

    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(5u));
    EXPECT_EQ(transport.requests[0].path, std::string("/internal/wydm/quest/42"));
    EXPECT_EQ(transport.requests[1].path, std::string("/internal/wydm/quest/42/event"));
    EXPECT_EQ(transport.requests[2].path, std::string("/internal/wydm/quest/42/claim"));
    EXPECT_EQ(transport.requests[3].path, std::string("/internal/wydm/quest/42/warp"));
    EXPECT_EQ(transport.requests[4].path, std::string("/internal/wydm/quest/42/warp"));
}

TEST_CASE(phase13_quest_claim_409_conflict_grants_zero_rewards) {
    StubQuestTransport transport;
    transport.responses = {
        {409,
         R"({"error":"quest already claimed","already_claimed":true,"quest_id":1,"reward_exp":500,"reward_gold":2000,"reward_item_id":400,"reward_item_qty":10})",
         ""},
    };

    wydm::SidecarClient client(&transport);
    auto claimRes = client.ClaimQuestReward(42, 1);
    EXPECT_FALSE(claimRes.ok);
    EXPECT_TRUE(claimRes.alreadyClaimed);
    EXPECT_EQ(claimRes.statusCode, 409);

    uint64_t playerExp = 100;
    uint32_t playerGold = 50;
    int itemsGranted = 0;

    const bool applied = wydm::ApplyQuestClaimReward(
        claimRes,
        [&](uint32_t exp) { playerExp += exp; },
        [&](uint32_t gold) { playerGold += gold; },
        [&](uint16_t, uint16_t) { ++itemsGranted; });

    EXPECT_FALSE(applied);
    EXPECT_EQ(playerExp, static_cast<uint64_t>(100u));
    EXPECT_EQ(playerGold, static_cast<uint32_t>(50u));
    EXPECT_EQ(itemsGranted, 0);
}
