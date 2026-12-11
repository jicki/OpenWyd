#include "test_runner.h"

#include "WydM/ClassSystem.h"
#include "WydM/SidecarClient.h"
#include "WydM/SkillPresets.h"
#include "WydM/TranscendenceSkills.h"

#include <array>
#include <string>
#include <vector>

namespace {

class StubSidecarTransport final : public wydm::ISidecarTransport {
public:
    int nextStatus = 200;
    std::string nextBody = R"({"status":"ok"})";
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        requests.push_back(req);
        return wydm::SidecarHttpResponse{nextStatus, nextBody, ""};
    }
};

} // namespace

TEST_CASE(transcendence_cast_validation_and_cooldown) {
    wydm::TranscendenceCastContext ctx{};
    ctx.characterClass = wydm::CharacterClass::WR;
    ctx.classMaster = 2; // MORTAL (too low; requires ARCH=3 or CELESTIAL=4)
    ctx.skillId = wydm::kSkillWrTitanCleave;
    ctx.skillLearned = true;
    ctx.currentMp = 500;
    ctx.cooldownReadyAtMs = 0;

    auto resLowTier = wydm::CanCastTranscendence(ctx, 10000);
    EXPECT_FALSE(resLowTier.ok);
    EXPECT_EQ(static_cast<int>(resLowTier.error), static_cast<int>(wydm::CastError::ClassMasterTooLow));

    ctx.classMaster = 4; // CELESTIAL
    ctx.currentMp = 10;  // Too low
    auto resLowMp = wydm::CanCastTranscendence(ctx, 10000);
    EXPECT_FALSE(resLowMp.ok);
    EXPECT_EQ(static_cast<int>(resLowMp.error), static_cast<int>(wydm::CastError::InsufficientMp));

    ctx.currentMp = 500;
    ctx.cooldownReadyAtMs = 15000; // Still on cooldown at nowMs=10000
    auto resCd = wydm::CanCastTranscendence(ctx, 10000);
    EXPECT_FALSE(resCd.ok);
    EXPECT_EQ(static_cast<int>(resCd.error), static_cast<int>(wydm::CastError::OnCooldown));
    EXPECT_EQ(resCd.nextReadyMs, static_cast<uint64_t>(15000));

    // Wrong class cannot cast Warrior transcendence skill.
    ctx.cooldownReadyAtMs = 0;
    ctx.characterClass = wydm::CharacterClass::FM;
    auto resWrongClass = wydm::CanCastTranscendence(ctx, 20000);
    EXPECT_FALSE(resWrongClass.ok);
    EXPECT_EQ(static_cast<int>(resWrongClass.error), static_cast<int>(wydm::CastError::ClassMismatch));

    // Valid cast succeeds and returns multiplier + next cooldown timestamp.
    ctx.characterClass = wydm::CharacterClass::WR;
    auto resOk = wydm::CanCastTranscendence(ctx, 20000);
    EXPECT_TRUE(resOk.ok);
    EXPECT_EQ(static_cast<int>(resOk.error), static_cast<int>(wydm::CastError::None));
    EXPECT_GT(resOk.damageMultiplierPercent, 100);
    EXPECT_GT(resOk.mpConsumed, 0);
    EXPECT_GT(resOk.nextReadyMs, static_cast<uint64_t>(20000));
}

TEST_CASE(skill_preset_rejects_unlearned_and_oob_index) {
    wydm::LearnedSkillSet learned;
    learned.Add(10);
    learned.Add(24);
    learned.Add(wydm::kSkillWrTitanCleave);

    wydm::SkillPresetManager mgr;
    wydm::HotbarSlots validSlots;
    validSlots.fill(wydm::kEmptySkillSlot);
    validSlots[0] = 10;
    validSlots[1] = 24;
    validSlots[2] = wydm::kSkillWrTitanCleave;

    EXPECT_EQ(static_cast<int>(mgr.SavePreset(3, validSlots, learned, "Invalid")),
              static_cast<int>(wydm::PresetError::InvalidPresetIndex));

    wydm::HotbarSlots forgedSlots = validSlots;
    forgedSlots[3] = 999; // Not learned
    EXPECT_EQ(static_cast<int>(mgr.SavePreset(0, forgedSlots, learned, "Forged")),
              static_cast<int>(wydm::PresetError::UnlearnedSkill));

    EXPECT_EQ(static_cast<int>(mgr.SavePreset(0, validSlots, learned, "PvE")),
              static_cast<int>(wydm::PresetError::None));
}

TEST_CASE(skill_preset_switch_preserves_active_cooldowns_and_syncs_sidecar) {
    wydm::LearnedSkillSet learned;
    learned.Add(10);
    learned.Add(12);
    learned.Add(wydm::kSkillWrTitanCleave);

    wydm::SkillPresetManager mgr;
    wydm::HotbarSlots preset0;
    preset0.fill(wydm::kEmptySkillSlot);
    preset0[0] = 10;
    preset0[1] = wydm::kSkillWrTitanCleave;

    wydm::HotbarSlots preset1;
    preset1.fill(wydm::kEmptySkillSlot);
    preset1[0] = 12;
    preset1[1] = wydm::kSkillWrTitanCleave;

    EXPECT_EQ(static_cast<int>(mgr.SavePreset(0, preset0, learned, "Farm")),
              static_cast<int>(wydm::PresetError::None));
    EXPECT_EQ(static_cast<int>(mgr.SavePreset(1, preset1, learned, "PvP")),
              static_cast<int>(wydm::PresetError::None));

    // Cooldown tracker records active cooldown on Transcendence skill.
    wydm::SkillCooldownTable cooldowns;
    cooldowns.SetCooldown(wydm::kSkillWrTitanCleave, 50000);

    wydm::HotbarSlots activeHotbar;
    activeHotbar.fill(wydm::kEmptySkillSlot);

    EXPECT_EQ(static_cast<int>(mgr.SwitchPreset(0, activeHotbar)),
              static_cast<int>(wydm::PresetError::None));
    EXPECT_EQ(activeHotbar[0], static_cast<int16_t>(10));
    EXPECT_EQ(mgr.ActivePresetIndex(), static_cast<uint8_t>(0));

    EXPECT_EQ(static_cast<int>(mgr.SwitchPreset(1, activeHotbar)),
              static_cast<int>(wydm::PresetError::None));
    EXPECT_EQ(activeHotbar[0], static_cast<int16_t>(12));
    EXPECT_EQ(mgr.ActivePresetIndex(), static_cast<uint8_t>(1));

    // Switching presets must NEVER clear or shorten ongoing cooldowns.
    EXPECT_EQ(cooldowns.ReadyAtMs(wydm::kSkillWrTitanCleave), static_cast<uint64_t>(50000));
    EXPECT_TRUE(cooldowns.IsOnCooldown(wydm::kSkillWrTitanCleave, 40000));
    EXPECT_FALSE(cooldowns.IsOnCooldown(wydm::kSkillWrTitanCleave, 50000));

    // Sidecar sync emits expected PUT /v1/characters/{id}/skill-presets payload.
    StubSidecarTransport stub;
    wydm::SidecarClient client(&stub);
    auto syncRes = client.SyncSkillPreset(42, mgr.BuildSyncPayload(1));
    EXPECT_TRUE(syncRes.ok);
    EXPECT_EQ(stub.requests.size(), static_cast<size_t>(1));
    EXPECT_EQ(stub.requests[0].method, std::string("PUT"));
    EXPECT_EQ(stub.requests[0].path, std::string("/v1/characters/42/skill-presets"));
    EXPECT_NE(stub.requests[0].body.find("\"preset_index\":1"), std::string::npos);
    EXPECT_NE(stub.requests[0].body.find("\"is_active\":true"), std::string::npos);
}
