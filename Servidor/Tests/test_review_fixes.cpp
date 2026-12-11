#include "test_runner.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/AttributeTransfer.h"
#include "WydM/ClassSystem.h"
#include "WydM/DungeonAndWarRules.h"
#include "WydM/EquipmentEnhance.h"
#include "WydM/SeasonPass.h"
#include "WydM/SessionRegistry.h"
#include "WydM/SidecarClient.h"
#include "WydM/SkillPresets.h"
#include "WydM/TranscendenceSkills.h"

#include <array>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

class RecordingTransport final : public wydm::ISidecarTransport {
public:
    int statusCode = 201;
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        requests.push_back(req);
        return wydm::SidecarHttpResponse{statusCode, R"({"status":"ok"})", ""};
    }
};

} // namespace

// Critical #1 & #2 & #8: ClassCodeName, LevelItem wildcard for 5 classes, Arch/Celestial Warrior equip class.
TEST_CASE(review_fix_warrior_ranking_levelitem_and_arch_equip_class) {
    EXPECT_EQ(std::string(wydm::ClassCodeName(0)), std::string("TK"));
    EXPECT_EQ(std::string(wydm::ClassCodeName(4)), std::string("WR"));
    EXPECT_EQ(std::string(wydm::ClassCodeName(-1)), std::string("UNKNOWN"));
    EXPECT_EQ(std::string(wydm::ClassCodeName(5)), std::string("UNKNOWN"));

    // LevelItem wildcard cls=4 must populate all 5 classes (0..4) safely.
    auto wildcardClasses = wydm::ResolveLevelItemTargetClasses(4);
    EXPECT_EQ(wildcardClasses.size(), static_cast<size_t>(5));
    EXPECT_EQ(wildcardClasses[4], 4);

    auto singleClass = wydm::ResolveLevelItemTargetClasses(0);
    EXPECT_EQ(singleClass.size(), static_cast<size_t>(1));
    EXPECT_EQ(singleClass[0], 0);

    // Arch/Celestial Warrior sharing TK placeholder face (sIndex=1) must still resolve to WR (4) for EF_CLASS.
    EXPECT_EQ(wydm::ResolveEquipCheckClass(4, ARCH, 1), 4);
    EXPECT_EQ(wydm::ResolveEquipCheckClass(4, CELESTIAL, 1), 4);
    // Classical Arch TK/FM/BM/HT keep MortalFace/10 behavior.
    EXPECT_EQ(wydm::ResolveEquipCheckClass(0, ARCH, 21), 2);
}

// Critical #3: Session isolation across disconnect/reconnect on the same conn slot, and DB ID validation.
TEST_CASE(review_fix_session_isolation_prevents_cross_player_leakage) {
    wydm::PlayerSessionRegistry reg;
    reg.BindSession(/*conn=*/5, "ALICE", 0, /*accountId=*/1001, /*characterId=*/2001);

    wydm::LearnedSkillSet aliceLearned;
    aliceLearned.Add(10);
    wydm::HotbarSlots aliceSlots;
    aliceSlots.fill(wydm::kEmptySkillSlot);
    aliceSlots[0] = 10;
    EXPECT_EQ(static_cast<int>(reg.PresetsFor(5).SavePreset(0, aliceSlots, aliceLearned, "Alice")),
              static_cast<int>(wydm::PresetError::None));
    reg.CooldownsFor(5).SetCooldown(wydm::kSkillWrTitanCleave, 99999);
    reg.EnhancePityFor(5) = 7;
    reg.SeasonStateFor(5, 1).points = 500;
    reg.SeasonStateFor(5, 1).premiumUnlocked = true;

    // Alice disconnects -> conn 5 is wiped completely.
    reg.ClearConn(5);

    // Bob logs in on the SAME socket slot conn=5 -> zero state inherited from Alice.
    reg.BindSession(/*conn=*/5, "BOB", 0, /*accountId=*/1002, /*characterId=*/2002);
    EXPECT_EQ(reg.CharacterIdFor(5), static_cast<int64_t>(2002));
    EXPECT_EQ(reg.AccountIdFor(5), static_cast<int64_t>(1002));
    EXPECT_EQ(reg.PresetsFor(5).GetPresetSlots(0)[0], wydm::kEmptySkillSlot);
    EXPECT_EQ(reg.CooldownsFor(5).ReadyAtMs(wydm::kSkillWrTitanCleave), static_cast<uint64_t>(0));
    EXPECT_EQ(reg.EnhancePityFor(5), 0);
    EXPECT_EQ(reg.SeasonStateFor(5, 1).points, static_cast<int64_t>(0));
    EXPECT_FALSE(reg.SeasonStateFor(5, 1).premiumUnlocked);

    // Unbound conn has persistent ID 0 (must not write to sidecar under fake ID=conn).
    EXPECT_EQ(reg.CharacterIdFor(9), static_cast<int64_t>(0));
}

// Critical #6: Non-overlapping SecLearnedSkill bits (16..23), class filtering, and no hotbar truncation.
TEST_CASE(review_fix_sec_learned_bits_and_hotbar_encoding) {
    // Legacy SecLearnedSkill bits 0,1,4,8 (0x113) must NOT unlock Transcendence skills 300..307.
    auto legacyOnly = wydm::LearnedSkillSet::FromMobBitmasks(0, 0x113u, 4);
    EXPECT_FALSE(legacyOnly.Contains(wydm::kSkillWrTitanCleave));

    // Bit 16 + (304 - 300) = bit 20 unlocks WR TitanCleave ONLY for WR (cls=4), not for FM (cls=1).
    const uint32_t wrTransBit = wydm::TranscendenceSkillBitMask(wydm::kSkillWrTitanCleave);
    EXPECT_EQ(wrTransBit, static_cast<uint32_t>(1u << 20));
    auto wrLearned = wydm::LearnedSkillSet::FromMobBitmasks(0, wrTransBit, 4);
    EXPECT_TRUE(wrLearned.Contains(wydm::kSkillWrTitanCleave));
    auto fmLearned = wydm::LearnedSkillSet::FromMobBitmasks(0, wrTransBit, 1);
    EXPECT_FALSE(fmLearned.Contains(wydm::kSkillWrTitanCleave));

    // Legacy 1-byte hotbar encoding must map skill IDs > 254 (e.g. 304) to 255 (empty), never wrap to 48.
    EXPECT_EQ(wydm::EncodeLegacyHotbarByte(10), static_cast<uint8_t>(10));
    EXPECT_EQ(wydm::EncodeLegacyHotbarByte(-1), static_cast<uint8_t>(255));
    EXPECT_EQ(wydm::EncodeLegacyHotbarByte(wydm::kSkillWrTitanCleave), static_cast<uint8_t>(255));
}

// Critical #4 & Important #4: Full EnhanceV2 cost/slot/idempotency/sanc encoding & destroyed=0.
TEST_CASE(review_fix_enhance_v2_costs_sanc_encoding_and_destroyed_level) {
    // +0 item with empty effect slots receives EF_SANC=1 after safe enhance.
    STRUCT_ITEM sword{};
    sword.sIndex = 861;
    int64_t gold = 100000;
    int stones = 1;
    int protScrolls = 0;
    int pity = 0;
    wydm::TransferLedger ledger;

    // Requesting protection with 0 protection scrolls must fail with zero mutation.
    wydm::EnhanceV2Request req{};
    req.idempotencyKey = "enh-no-prot";
    req.characterId = 2001;
    req.itemPos = 64;
    req.goldCost = 50000;
    req.stoneCost = 1;
    req.useProtection = true;
    req.item = &sword;
    req.playerGold = &gold;
    req.stoneCount = &stones;
    req.protectionCount = &protScrolls;
    req.pityCounter = &pity;

    auto noProt = wydm::ExecuteEnhanceV2(ledger, req, 0.1);
    EXPECT_FALSE(noProt.ok);
    EXPECT_EQ(static_cast<int>(noProt.error), static_cast<int>(wydm::EnhanceV2Error::InsufficientProtection));
    EXPECT_EQ(gold, static_cast<int64_t>(100000));
    EXPECT_EQ(stones, 1);

    // Non-equipment (itemPos == 0) rejected.
    req.useProtection = false;
    req.itemPos = 0;
    auto nonEquip = wydm::ExecuteEnhanceV2(ledger, req, 0.1);
    EXPECT_FALSE(nonEquip.ok);
    EXPECT_EQ(static_cast<int>(nonEquip.error), static_cast<int>(wydm::EnhanceV2Error::NotEnhanceable));

    // Valid +0 -> +1 allocates EF_SANC slot and deducts gold + stone.
    req.itemPos = 64;
    req.idempotencyKey = "enh-plus-1";
    auto ok1 = wydm::ExecuteEnhanceV2(ledger, req, 0.1);
    EXPECT_TRUE(ok1.ok);
    EXPECT_EQ(wydm::DecodeItemSanc(sword), 1);
    EXPECT_EQ(gold, static_cast<int64_t>(50000));
    EXPECT_EQ(stones, 0);

    // Replaying same idempotencyKey rejected.
    stones = 5;
    auto dup = wydm::ExecuteEnhanceV2(ledger, req, 0.1);
    EXPECT_FALSE(dup.ok);
    EXPECT_EQ(static_cast<int>(dup.error), static_cast<int>(wydm::EnhanceV2Error::DuplicateIdempotencyKey));
    EXPECT_EQ(stones, 5);

    // 7.69 +10..+15 encoding (230..253) round-trips accurately.
    STRUCT_ITEM highItem{};
    highItem.sIndex = 861;
    EXPECT_TRUE(wydm::EncodeItemSanc(highItem, 12));
    EXPECT_EQ(wydm::DecodeItemSanc(highItem), 12);
    EXPECT_EQ(highItem.stEffect[0].cValue, static_cast<unsigned char>(238));

    // Destroyed item reports newLevel = 0 (not 12).
    wydm::EnhanceRequest breakReq{13, 0, false};
    auto breakOut = wydm::EvaluateEnhance(breakReq, 0.99);
    EXPECT_TRUE(breakOut.destroyed);
    EXPECT_EQ(breakOut.newLevel, 0);
}

// Critical #5 & Important #4: Slot aliasing & invalid catalyst rejected in AttributeTransfer.
TEST_CASE(review_fix_attribute_transfer_aliasing_catalyst_and_sanc_decode) {
    wydm::TransferLedger ledger;
    STRUCT_ITEM src{};
    src.sIndex = 861;
    EXPECT_TRUE(wydm::EncodeItemSanc(src, 12)); // raw cValue = 238
    STRUCT_ITEM dst{};
    dst.sIndex = 910;
    STRUCT_ITEM junkMat{};
    junkMat.sIndex = 400; // potion, not allowed transfer catalyst

    int64_t gold = 500000;
    int matCount = 2;

    wydm::TransferRequest req{};
    req.idempotencyKey = "tx-alias";
    req.characterId = 2001;
    req.sourcePos = 64;
    req.targetPos = 64;
    req.sourceGrade = 1;
    req.targetGrade = 2;
    req.goldCost = 100000;
    req.materialCost = 1;
    req.sourceItem = &src;
    req.targetItem = &dst;
    req.materialItem = &dst; // ALIASED WITH TARGET!
    req.playerGold = &gold;
    req.materialCount = &matCount;

    auto aliasRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_FALSE(aliasRes.ok);
    EXPECT_EQ(static_cast<int>(aliasRes.error), static_cast<int>(wydm::TransferError::SlotAliasing));

    // Invalid catalyst item ID rejected.
    req.materialItem = &junkMat;
    req.validateCatalyst = true;
    auto badMatRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_FALSE(badMatRes.ok);
    EXPECT_EQ(static_cast<int>(badMatRes.error), static_cast<int>(wydm::TransferError::InvalidMaterial));

    // Valid catalyst transfers +12 and reports decoded enhance level 12 (not raw 238).
    STRUCT_ITEM validMat{};
    validMat.sIndex = wydm::kTransferCatalystItemId;
    req.materialItem = &validMat;
    req.idempotencyKey = "tx-valid-12";
    auto okRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_TRUE(okRes.ok);
    EXPECT_EQ(okRes.transferredEnhanceLevel, static_cast<int16_t>(12));
    EXPECT_EQ(wydm::DecodeItemSanc(dst), 12);
}

// Critical #7: Symmetric diplomacy cleanup & unlinking old partners.
TEST_CASE(review_fix_siege_diplomacy_symmetry_and_partner_unlink) {
    wydm::KingdomAndSiegeController ctrl;
    ctrl.SetGuildAlly(10, 20);
    ctrl.SetGuildAlly(10, 30); // Must unlink 20 -> 10!
    EXPECT_EQ(ctrl.GetGuildAlly(20), static_cast<uint16_t>(0));
    EXPECT_EQ(ctrl.GetGuildAlly(10), static_cast<uint16_t>(30));
    EXPECT_EQ(ctrl.GetGuildAlly(30), static_cast<uint16_t>(10));

    // Legacy table symmetric conflict cleanup.
    std::array<uint16_t, 64> warTable{};
    std::array<uint16_t, 64> allyTable{};
    warTable[50] = 30;
    warTable[30] = 50;
    allyTable[50] = 30;
    allyTable[30] = 50;

    ctrl.ReconcileLegacyTables(warTable.data(), allyTable.data(), warTable.size(), 10, 50);
    EXPECT_EQ(warTable[50], static_cast<uint16_t>(0));
    EXPECT_EQ(warTable[30], static_cast<uint16_t>(0));
}

// Important #3 & #6: SeasonPass overflow saturation, reward rollback, UTF-8 JSON & seasonId path validation.
TEST_CASE(review_fix_season_overflow_reward_rollback_and_sidecar_hardening) {
    wydm::SeasonPassEngine engine(100, 50);
    wydm::SeasonAccountState state{};
    state.seasonId = 1;
    state.points = std::numeric_limits<int64_t>::max() - 10;

    // Must saturate without signed overflow UB.
    auto d = engine.ApplyEvent(state, wydm::SeasonEvent{1, wydm::SeasonEventType::QuestComplete, 500});
    EXPECT_TRUE(d.applied);
    EXPECT_EQ(state.points, std::numeric_limits<int64_t>::max());
    EXPECT_EQ(state.tier, static_cast<uint16_t>(50));

    // ClaimAndSync rolls back claimed bit if sidecar returns HTTP 500.
    RecordingTransport failing;
    failing.statusCode = 500;
    wydm::SidecarClient failClient(&failing);
    auto claimFail = engine.ClaimAndSyncMilestone(state, 1, 1, false, 7001, &failClient);
    EXPECT_FALSE(claimFail.ok);
    EXPECT_EQ(state.freeClaimedBitmap, static_cast<uint64_t>(0));

    // Successful claim grants non-zero gold reward.
    RecordingTransport okTrans;
    okTrans.statusCode = 200;
    wydm::SidecarClient okClient(&okTrans);
    auto claimOk = engine.ClaimAndSyncMilestone(state, 1, 1, false, 7001, &okClient);
    EXPECT_TRUE(claimOk.ok);
    EXPECT_GT(claimOk.goldReward, 0);

    // Sidecar UTF-8 preservation & seasonId path injection rejection.
    std::string utf8 = "PvE-\xE6\x88\x98\xE5\xA3\xAB"; // "PvE-战士"
    EXPECT_EQ(wydm::SidecarClient::EscapeJson(utf8), utf8);

    wydm::SeasonProgressSyncPayload badSeason{};
    badSeason.seasonId = "season-1\r\nEvil: true";
    badSeason.accountId = 7001;
    auto badRes = okClient.SyncSeasonProgress(badSeason);
    EXPECT_FALSE(badRes.ok);
}
