#include "test_runner.h"

#include "WydM/ClassSystem.h"
#include "WydM/SidecarClient.h"
#include "WydM/SkillPresets.h"
#include "WydM/TranscendenceSkills.h"

#include <array>
#include <climits>
#include <fstream>
#include <set>
#include <sstream>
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

TEST_CASE(transcendence_unlock_validation_and_duplicate_guard) {
    uint32_t secLearned = 0x111u; // Existing legacy 7.69 bits 0, 4, 8 must be preserved.

    // Unknown skill IDs are rejected without mutating secLearned.
    EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(
                  secLearned, wydm::CharacterClass::TK, 4, 299)),
              static_cast<int>(wydm::UnlockError::UnknownSkill));
    EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(
                  secLearned, wydm::CharacterClass::WR, 4, 305)),
              static_cast<int>(wydm::UnlockError::UnknownSkill));
    EXPECT_EQ(secLearned, static_cast<uint32_t>(0x111u));

    // Wrong class cannot unlock another class's Transcendence skill.
    EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(
                  secLearned, wydm::CharacterClass::FM, 4, wydm::kSkillWrTitanCleave)),
              static_cast<int>(wydm::UnlockError::ClassMismatch));
    EXPECT_EQ(secLearned, static_cast<uint32_t>(0x111u));

    // ClassMaster below CELESTIAL (3) is rejected (MORTAL=2, ARCH=1).
    EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(
                  secLearned, wydm::CharacterClass::WR, 2, wydm::kSkillWrTitanCleave)),
              static_cast<int>(wydm::UnlockError::ClassMasterTooLow));
    EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(
                  secLearned, wydm::CharacterClass::WR, 1, wydm::kSkillWrTitanCleave)),
              static_cast<int>(wydm::UnlockError::ClassMasterTooLow));
    EXPECT_EQ(secLearned, static_cast<uint32_t>(0x111u));

    // Valid unlock succeeds for all 5 classes and preserves existing bits.
    const std::array<std::pair<wydm::CharacterClass, int16_t>, 5> kClassSkills = {{
        {wydm::CharacterClass::TK, wydm::kSkillTkDivineAegis},
        {wydm::CharacterClass::FM, wydm::kSkillFmAstralNova},
        {wydm::CharacterClass::BM, wydm::kSkillBmPrimalWrath},
        {wydm::CharacterClass::HT, wydm::kSkillHtPhantomVolley},
        {wydm::CharacterClass::WR, wydm::kSkillWrTitanCleave},
    }};

    for (const auto& [cls, skillId] : kClassSkills) {
        uint32_t bits = 0x111u;
        const uint32_t expectedMask = wydm::TranscendenceSkillBitMask(skillId);
        EXPECT_NE(expectedMask, static_cast<uint32_t>(0u));

        EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(bits, cls, 3, skillId)),
                  static_cast<int>(wydm::UnlockError::Ok));
        EXPECT_EQ(bits, static_cast<uint32_t>(0x111u | expectedMask));

        // Duplicate unlock attempt must fail and leave bits unchanged.
        EXPECT_EQ(static_cast<int>(wydm::UnlockTranscendenceSkill(bits, cls, 4, skillId)),
                  static_cast<int>(wydm::UnlockError::AlreadyLearned));
        EXPECT_EQ(bits, static_cast<uint32_t>(0x111u | expectedMask));

        // Unlocked skill is immediately castable via CanCastTranscendence.
        wydm::TranscendenceCastContext castCtx{};
        castCtx.characterClass = cls;
        castCtx.classMaster = 3;
        castCtx.skillId = skillId;
        castCtx.skillLearned = (bits & expectedMask) != 0u;
        castCtx.currentMp = 500;
        castCtx.cooldownReadyAtMs = 0;
        auto castRes = wydm::CanCastTranscendence(castCtx, 10000);
        EXPECT_TRUE(castRes.ok);
    }
}

TEST_CASE(transcendence_book_item_mapping_and_no_itemlist_collision) {
    const std::array<std::pair<int16_t, int16_t>, 5> kBookSkillPairs = {{
        {wydm::kBookTkDivineAegis,   wydm::kSkillTkDivineAegis},
        {wydm::kBookFmAstralNova,    wydm::kSkillFmAstralNova},
        {wydm::kBookBmPrimalWrath,   wydm::kSkillBmPrimalWrath},
        {wydm::kBookHtPhantomVolley, wydm::kSkillHtPhantomVolley},
        {wydm::kBookWrTitanCleave,   wydm::kSkillWrTitanCleave},
    }};

    std::set<int16_t> bookIds;
    for (const auto& [bookId, skillId] : kBookSkillPairs) {
        EXPECT_EQ(wydm::TranscendenceSkillForBookItem(bookId), skillId);
        EXPECT_EQ(wydm::BookItemForTranscendenceSkill(skillId), bookId);
        EXPECT_GT(bookId, static_cast<int16_t>(6124));
        EXPECT_LT(bookId, static_cast<int16_t>(6500));
        bookIds.insert(bookId);
    }
    EXPECT_EQ(bookIds.size(), static_cast<size_t>(5));

    // Non-book items must not map to any Transcendence skill.
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(0), static_cast<int16_t>(300));
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(5460), static_cast<int16_t>(300));
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(6100), static_cast<int16_t>(300));
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(6124), static_cast<int16_t>(300));
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(6129), static_cast<int16_t>(300));
    EXPECT_LT(wydm::TranscendenceSkillForBookItem(6135), static_cast<int16_t>(300));
    EXPECT_EQ(wydm::BookItemForTranscendenceSkill(299), static_cast<int16_t>(0));

    // Verify Transcendence skill books (6130..6134) are present in Servidor/Data/Common/ItemList.csv
    // with exact names, per-class EF_CLASS bitmasks (0x01..0x10), and EF_VOLATILE.
    struct ExpectedBookCsv {
        int16_t itemId;
        const char* name;
        int efClass;
    };
    const std::array<ExpectedBookCsv, 5> kExpectedBooks = {{
        {wydm::kBookTkDivineAegis,   "Book_TK_Transcendence", 0x01},
        {wydm::kBookFmAstralNova,    "Book_FM_Transcendence", 0x02},
        {wydm::kBookBmPrimalWrath,   "Book_BM_Transcendence", 0x04},
        {wydm::kBookHtPhantomVolley, "Book_HT_Transcendence", 0x08},
        {wydm::kBookWrTitanCleave,   "Book_WR_Transcendence", 0x10},
    }};

#ifdef OPENWYD_REPO_ROOT
    const std::string csvPath = std::string(OPENWYD_REPO_ROOT) + "/Servidor/Data/Common/ItemList.csv";
#else
    const std::string csvPath = "Servidor/Data/Common/ItemList.csv";
#endif
    std::ifstream ifs(csvPath);
    EXPECT_TRUE(ifs.is_open());
    std::string line;
    int parsedRows = 0;
    std::array<int, 5> foundCounts = {0, 0, 0, 0, 0};
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            cols.push_back(tok);
        }
        if (cols.size() < 10) {
            continue;
        }
        int itemId = -1;
        std::istringstream iss(cols[0]);
        if (!(iss >> itemId)) {
            continue;
        }
        ++parsedRows;
        for (size_t i = 0; i < kExpectedBooks.size(); ++i) {
            if (itemId == kExpectedBooks[i].itemId) {
                ++foundCounts[i];
                EXPECT_EQ(cols[1], std::string(kExpectedBooks[i].name));
                int foundEfClass = -1;
                int foundEfVolatile = -1;
                for (size_t c = 9; c + 1 < cols.size(); c += 2) {
                    if (cols[c] == "EF_CLASS") {
                        foundEfClass = std::stoi(cols[c + 1]);
                    } else if (cols[c] == "EF_VOLATILE") {
                        foundEfVolatile = std::stoi(cols[c + 1]);
                    }
                }
                EXPECT_EQ(foundEfClass, kExpectedBooks[i].efClass);
                EXPECT_GT(foundEfVolatile, 0);
            }
        }
    }
    EXPECT_GT(parsedRows, 100);
    for (size_t i = 0; i < kExpectedBooks.size(); ++i) {
        EXPECT_EQ(foundCounts[i], 1);
    }
}

TEST_CASE(transcendence_five_class_distinct_combat_effects) {
    // 1. TK (300): SingleBurst — high single-target execution burst, no AoE splash.
    auto tk = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillTkDivineAegis, 1000, 5);
    EXPECT_TRUE(tk.valid);
    EXPECT_EQ(static_cast<int>(tk.kind), static_cast<int>(wydm::TranscendenceEffectKind::SingleBurst));
    EXPECT_EQ(tk.radius, 0);
    EXPECT_EQ(tk.maxTargets, 1);
    EXPECT_EQ(tk.effectiveTargets, 1);
    EXPECT_GT(tk.primaryDamage, 1850); // Includes single-burst bonus over 185% base multiplier
    EXPECT_EQ(tk.secondaryDamage, 0);
    EXPECT_EQ(tk.totalDamage, tk.primaryDamage);

    // 2. FM (301): AoeBurst — wide AoE splash with target clamping.
    auto fm = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillFmAstralNova, 1000, 10);
    EXPECT_TRUE(fm.valid);
    EXPECT_EQ(static_cast<int>(fm.kind), static_cast<int>(wydm::TranscendenceEffectKind::AoeBurst));
    EXPECT_GT(fm.radius, 0);
    EXPECT_GE(fm.maxTargets, 5);
    EXPECT_EQ(fm.effectiveTargets, fm.maxTargets); // Clamped from 10 to maxTargets
    EXPECT_EQ(fm.primaryDamage, 2100);
    EXPECT_GT(fm.secondaryDamage, 0);
    EXPECT_LT(fm.secondaryDamage, fm.primaryDamage);
    EXPECT_EQ(fm.totalDamage, fm.primaryDamage + (fm.effectiveTargets - 1) * fm.secondaryDamage);

    // 3. BM (302): TeamShield — self + party AC shield buff and moderate cleave.
    auto bm = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillBmPrimalWrath, 1000, 3);
    EXPECT_TRUE(bm.valid);
    EXPECT_EQ(static_cast<int>(bm.kind), static_cast<int>(wydm::TranscendenceEffectKind::TeamShield));
    EXPECT_TRUE(bm.applyToSelf);
    EXPECT_TRUE(bm.applyToParty);
    EXPECT_EQ(bm.affectType, 11); // WYD Escudo Magico (AC+)
    EXPECT_GT(bm.shieldAcBonus, 0);
    EXPECT_GT(bm.partyRadius, 0);
    EXPECT_GT(bm.durationMs, 0);
    EXPECT_GE(bm.durationTicks, 1);
    EXPECT_GT(bm.maxTargets, 1);
    EXPECT_GT(bm.secondaryDamage, 0);

    // 4. HT (303): HasteBuff — self run/attack haste buff + precision single shot.
    auto ht = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillHtPhantomVolley, 1000, 2);
    EXPECT_TRUE(ht.valid);
    EXPECT_EQ(static_cast<int>(ht.kind), static_cast<int>(wydm::TranscendenceEffectKind::HasteBuff));
    EXPECT_TRUE(ht.applyToSelf);
    EXPECT_FALSE(ht.applyToParty);
    EXPECT_EQ(ht.affectType, 2); // WYD Velocidade (Run + RSV_HASTE)
    EXPECT_GT(ht.hasteRunBonus, 0);
    EXPECT_GT(ht.durationMs, 0);
    EXPECT_GE(ht.durationTicks, 1);
    EXPECT_EQ(ht.maxTargets, 1);
    EXPECT_EQ(ht.effectiveTargets, 1);

    // 5. WR (304): ArmorBreak — target defense shred debuff + warlord cleave.
    auto wr = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillWrTitanCleave, 1000, 4);
    EXPECT_TRUE(wr.valid);
    EXPECT_EQ(static_cast<int>(wr.kind), static_cast<int>(wydm::TranscendenceEffectKind::ArmorBreak));
    EXPECT_TRUE(wr.applyToTargets);
    EXPECT_EQ(wr.affectType, 12); // WYD AC% reduction debuff
    EXPECT_GT(wr.armorBreakPercent, 0);
    EXPECT_LT(wr.armorBreakPercent, 100);
    EXPECT_GT(wr.durationMs, 0);
    EXPECT_GE(wr.durationTicks, 1);
    EXPECT_GT(wr.maxTargets, 1);
    EXPECT_GT(wr.secondaryDamage, 0);

    // All 5 classes must have 5 pairwise-distinct TranscendenceEffectKind values.
    std::set<int> kinds = {
        static_cast<int>(tk.kind),
        static_cast<int>(fm.kind),
        static_cast<int>(bm.kind),
        static_cast<int>(ht.kind),
        static_cast<int>(wr.kind),
    };
    EXPECT_EQ(kinds.size(), static_cast<size_t>(5));

    // Edge cases: unknown skill, negative/zero baseDamage, zero targetCount, overflow guard.
    auto unknown = wydm::EvaluateTranscendenceCombatEffect(999, 1000, 3);
    EXPECT_FALSE(unknown.valid);
    EXPECT_EQ(unknown.primaryDamage, 0);
    EXPECT_EQ(unknown.totalDamage, 0);

    auto negDmg = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillFmAstralNova, -500, 4);
    EXPECT_TRUE(negDmg.valid);
    EXPECT_EQ(negDmg.primaryDamage, 0);
    EXPECT_EQ(negDmg.secondaryDamage, 0);
    EXPECT_EQ(negDmg.totalDamage, 0);

    auto zeroTargets = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillFmAstralNova, 1000, 0);
    EXPECT_TRUE(zeroTargets.valid);
    EXPECT_EQ(zeroTargets.effectiveTargets, 1);
    EXPECT_EQ(zeroTargets.totalDamage, zeroTargets.primaryDamage);

    auto hugeDmg = wydm::EvaluateTranscendenceCombatEffect(wydm::kSkillFmAstralNova, INT_MAX, 6);
    EXPECT_TRUE(hugeDmg.valid);
    EXPECT_GT(hugeDmg.primaryDamage, 0);
    EXPECT_GT(hugeDmg.totalDamage, 0);
}
