#include "test_runner.h"

#include "WydM/SeasonPass.h"
#include "WydM/SessionRegistry.h"
#include "WydM/SidecarClient.h"
#include "WydM/SkillPresets.h"

#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

class StubResolveTransport final : public wydm::ISidecarTransport {
public:
    int statusCode = 200;
    std::string responseBody;
    std::mutex mu;
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        std::lock_guard<std::mutex> lock(mu);
        requests.push_back(req);
        return wydm::SidecarHttpResponse{statusCode, responseBody, ""};
    }
};

} // namespace

TEST_CASE(session_hydration_binds_real_ids_and_restores_state) {
    wydm::PlayerSessionRegistry reg;

    const uint64_t gen = reg.BeginPendingBind(/*conn=*/12, "HERO01", /*slot=*/0);
    EXPECT_GT(gen, static_cast<uint64_t>(0));
    EXPECT_TRUE(reg.IsBound(12));
    EXPECT_EQ(reg.AccountIdFor(12), static_cast<int64_t>(0));
    EXPECT_EQ(reg.CharacterIdFor(12), static_cast<int64_t>(0));

    wydm::HydratedSessionData data{};
    data.accountId = 7001;
    data.characterId = 9002;
    data.pityCounter = 4;
    data.seasonId = 1;
    data.seasonPoints = 550;
    data.seasonTier = 5;
    data.seasonPremiumUnlocked = true;
    data.claimedRewards = {"free:1", "free:3", "premium:2"};

    wydm::SkillPresetSyncPayload preset0{};
    preset0.presetIndex = 0;
    preset0.name = "PvE";
    preset0.hotbarSlots = {10, 11, -1, 12};
    preset0.isActive = false;

    wydm::SkillPresetSyncPayload preset1{};
    preset1.presetIndex = 1;
    preset1.name = "PvP";
    preset1.hotbarSlots = {304, 15, -1};
    preset1.isActive = true;

    data.presets = {preset0, preset1};

    EXPECT_TRUE(reg.ApplyHydratedSession(12, gen, data));
    EXPECT_EQ(reg.AccountIdFor(12), static_cast<int64_t>(7001));
    EXPECT_EQ(reg.CharacterIdFor(12), static_cast<int64_t>(9002));
    EXPECT_EQ(reg.EnhancePityFor(12), 4);

    const auto& presets = reg.PresetsFor(12);
    EXPECT_EQ(presets.ActivePresetIndex(), static_cast<uint8_t>(1));
    EXPECT_EQ(presets.GetPresetSlots(0)[0], static_cast<int16_t>(10));
    EXPECT_EQ(presets.GetPresetSlots(0)[3], static_cast<int16_t>(12));
    EXPECT_EQ(presets.GetPresetSlots(1)[0], static_cast<int16_t>(304));
    EXPECT_EQ(presets.GetPresetSlots(1)[2], wydm::kEmptySkillSlot);

    const auto& season = reg.SeasonStateFor(12, 1);
    EXPECT_EQ(season.seasonId, static_cast<uint32_t>(1));
    EXPECT_EQ(season.points, static_cast<int64_t>(550));
    EXPECT_EQ(season.tier, static_cast<uint16_t>(5));
    EXPECT_TRUE(season.premiumUnlocked);
    EXPECT_EQ(season.freeClaimedBitmap, (uint64_t{1} << 0) | (uint64_t{1} << 2));
    EXPECT_EQ(season.premiumClaimedBitmap, (uint64_t{1} << 1));
}

TEST_CASE(session_hydration_rejects_stale_generation_after_clear_and_rebind) {
    wydm::PlayerSessionRegistry reg;

    const uint64_t aliceGen = reg.BeginPendingBind(/*conn=*/7, "ALICE", /*slot=*/0);
    EXPECT_GT(aliceGen, static_cast<uint64_t>(0));

    // Alice disconnects before her async HTTP resolve returns.
    reg.ClearConn(7);

    wydm::HydratedSessionData aliceData{};
    aliceData.accountId = 1001;
    aliceData.characterId = 2001;
    aliceData.pityCounter = 6;
    aliceData.seasonId = 1;
    aliceData.seasonPoints = 900;
    aliceData.seasonTier = 9;
    aliceData.seasonPremiumUnlocked = true;
    aliceData.freeClaimedBitmap = 0xFULL;

    // Late arrival while conn 7 is empty must be rejected and leave conn unbound.
    EXPECT_FALSE(reg.ApplyHydratedSession(7, aliceGen, aliceData));
    EXPECT_FALSE(reg.IsBound(7));
    EXPECT_EQ(reg.AccountIdFor(7), static_cast<int64_t>(0));
    EXPECT_EQ(reg.CharacterIdFor(7), static_cast<int64_t>(0));

    // Bob logs in on the same conn slot 7.
    const uint64_t bobGen = reg.BeginPendingBind(/*conn=*/7, "BOB", /*slot=*/1);
    EXPECT_NE(bobGen, aliceGen);

    // Late Alice response arriving after Bob logged in must be discarded without polluting Bob.
    EXPECT_FALSE(reg.ApplyHydratedSession(7, aliceGen, aliceData));
    EXPECT_EQ(reg.AccountIdFor(7), static_cast<int64_t>(0));
    EXPECT_EQ(reg.CharacterIdFor(7), static_cast<int64_t>(0));
    EXPECT_EQ(reg.EnhancePityFor(7), 0);
    EXPECT_EQ(reg.SeasonStateFor(7, 1).points, static_cast<int64_t>(0));
    EXPECT_EQ(reg.SeasonStateFor(7, 1).freeClaimedBitmap, static_cast<uint64_t>(0));
    EXPECT_FALSE(reg.SeasonStateFor(7, 1).premiumUnlocked);

    // Bob's matching generation succeeds.
    wydm::HydratedSessionData bobData{};
    bobData.accountId = 1002;
    bobData.characterId = 2002;
    bobData.pityCounter = 1;
    bobData.seasonId = 1;
    bobData.seasonPoints = 120;
    bobData.seasonTier = 1;
    EXPECT_TRUE(reg.ApplyHydratedSession(7, bobGen, bobData));
    EXPECT_EQ(reg.AccountIdFor(7), static_cast<int64_t>(1002));
    EXPECT_EQ(reg.CharacterIdFor(7), static_cast<int64_t>(2002));
    EXPECT_EQ(reg.EnhancePityFor(7), 1);
    EXPECT_EQ(reg.SeasonStateFor(7, 1).points, static_cast<int64_t>(120));
}

TEST_CASE(sidecar_client_async_resolve_queue_and_json_hydration) {
    StubResolveTransport transport;
    transport.statusCode = 200;
    transport.responseBody =
        R"({"account_id":42,"character_id":84,"presets":[{"id":1,"preset_index":0,"name":"Boss","hotbar_slots":[20,21,-1],"is_active":true}],"pity_counter":3,"season_progress":{"season_id":"season-1","account_id":42,"points":350,"tier":3,"claimed_rewards":["free:1","premium:3"],"extra_data":{"premium_unlocked":true}}})";

    wydm::SidecarClient client(&transport);
    wydm::PlayerSessionRegistry reg;

    const uint64_t gen = reg.BeginPendingBind(/*conn=*/19, "HERO01", /*slot=*/0);
    client.ResolveSessionAsync(/*conn=*/19, gen, "HERO01", /*slot=*/0, "season-1");

    std::vector<wydm::HydratedSessionResult> drained;
    for (int attempt = 0; attempt < 200 && drained.empty(); ++attempt) {
        drained = client.DrainHydratedSessions();
        if (drained.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    EXPECT_EQ(drained.size(), static_cast<size_t>(1));
    if (!drained.empty()) {
        const auto& res = drained[0];
        EXPECT_TRUE(res.ok);
        EXPECT_EQ(res.conn, 19);
        EXPECT_EQ(res.generation, gen);
        EXPECT_TRUE(reg.ApplyHydratedSession(res.conn, res.generation, res.data));
        EXPECT_EQ(reg.AccountIdFor(19), static_cast<int64_t>(42));
        EXPECT_EQ(reg.CharacterIdFor(19), static_cast<int64_t>(84));
        EXPECT_EQ(reg.EnhancePityFor(19), 3);
        EXPECT_EQ(reg.PresetsFor(19).GetPresetSlots(0)[0], static_cast<int16_t>(20));
        EXPECT_EQ(reg.PresetsFor(19).GetPresetSlots(0)[1], static_cast<int16_t>(21));
        EXPECT_EQ(reg.SeasonStateFor(19, 1).points, static_cast<int64_t>(350));
        EXPECT_EQ(reg.SeasonStateFor(19, 1).tier, static_cast<uint16_t>(3));
        EXPECT_TRUE(reg.SeasonStateFor(19, 1).premiumUnlocked);
        EXPECT_EQ(reg.SeasonStateFor(19, 1).freeClaimedBitmap, uint64_t{1} << 0);
        EXPECT_EQ(reg.SeasonStateFor(19, 1).premiumClaimedBitmap, uint64_t{1} << 2);
    }

    std::lock_guard<std::mutex> lock(transport.mu);
    EXPECT_EQ(transport.requests.size(), static_cast<size_t>(1));
    if (!transport.requests.empty()) {
        EXPECT_EQ(transport.requests[0].method, std::string("GET"));
        EXPECT_EQ(transport.requests[0].path, std::string("/v1/sessions/resolve?account=HERO01&slot=0&season_id=season-1"));
    }
    EXPECT_TRUE(client.DrainHydratedSessions().empty());
}

TEST_CASE(session_hydration_edge_cases_and_error_handling) {
    wydm::PlayerSessionRegistry reg;
    const uint64_t gen = reg.BeginPendingBind(/*conn=*/3, "EDGEUSER", /*slot=*/2);
    EXPECT_FALSE(reg.IsHydrated(3));

    // Reject zero generation or non-positive IDs.
    wydm::HydratedSessionData bad{};
    bad.accountId = 10;
    bad.characterId = 20;
    EXPECT_FALSE(reg.ApplyHydratedSession(3, 0, bad));

    bad.accountId = 0;
    EXPECT_FALSE(reg.ApplyHydratedSession(3, gen, bad));
    bad.accountId = 10;
    bad.characterId = -1;
    EXPECT_FALSE(reg.ApplyHydratedSession(3, gen, bad));
    EXPECT_FALSE(reg.IsHydrated(3));
    EXPECT_EQ(reg.AccountIdFor(3), static_cast<int64_t>(0));

    // HTTP 404 and malformed JSON must produce ok=false and leave registry untouched.
    StubResolveTransport errTransport;
    errTransport.statusCode = 404;
    errTransport.responseBody = R"({"error":"not found"})";
    wydm::SidecarClient errClient(&errTransport);
    auto r404 = errClient.ResolveSession(3, gen, "EDGE USER+1", 2, "season-1");
    EXPECT_FALSE(r404.ok);
    EXPECT_EQ(r404.statusCode, 404);
    {
        std::lock_guard<std::mutex> lock(errTransport.mu);
        EXPECT_EQ(errTransport.requests.size(), static_cast<size_t>(1));
        EXPECT_EQ(errTransport.requests[0].path,
                  std::string("/v1/sessions/resolve?account=EDGE%20USER%2B1&slot=2&season_id=season-1"));
    }

    errTransport.statusCode = 200;
    errTransport.responseBody = R"({"account_id":10,"character_id":)"; // truncated JSON
    auto rMalformed = errClient.ResolveSession(3, gen, "EDGEUSER", 2, "season-1");
    EXPECT_FALSE(rMalformed.ok);
}

TEST_CASE(sidecar_decode_chunked_body_handles_overflow_and_normal_chunks) {
    EXPECT_EQ(wydm::SidecarClient::DecodeChunkedBody("4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n"),
              std::string("Wikipedia"));

    // Huge 64-bit max hex size (would wrap around pos + chunkLen) must terminate cleanly.
    EXPECT_EQ(wydm::SidecarClient::DecodeChunkedBody("FFFFFFFFFFFFFFFF\r\nhello\r\n0\r\n\r\n"),
              std::string("hello\r\n0\r\n\r\n"));

    // Hex size exceeding ULONG_MAX triggers ERANGE and aborts immediately without looping.
    EXPECT_EQ(wydm::SidecarClient::DecodeChunkedBody("10000000000000000\r\nhello\r\n"),
              std::string(""));

    // Negative / non-hex chunk header must be rejected immediately.
    EXPECT_EQ(wydm::SidecarClient::DecodeChunkedBody("-1\r\nhello\r\n"),
              std::string(""));
}
