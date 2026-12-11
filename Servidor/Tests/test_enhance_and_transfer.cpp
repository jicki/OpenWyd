#include "test_runner.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/AttributeTransfer.h"
#include "WydM/EquipmentEnhance.h"
#include "WydM/SidecarClient.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

class StubEnhanceTransport final : public wydm::ISidecarTransport {
public:
    int statusCode = 201;
    std::vector<wydm::SidecarHttpRequest> requests;

    wydm::SidecarHttpResponse Send(const wydm::SidecarHttpRequest& req) override {
        requests.push_back(req);
        return wydm::SidecarHttpResponse{statusCode, R"({"status":"created"})", ""};
    }
};

STRUCT_ITEM MakeItem(short index, unsigned char sanc, unsigned char e1, unsigned char v1, unsigned char e2, unsigned char v2) {
    STRUCT_ITEM item{};
    item.sIndex = index;
    item.stEffect[0].cEffect = EF_SANC;
    item.stEffect[0].cValue = sanc;
    item.stEffect[1].cEffect = e1;
    item.stEffect[1].cValue = v1;
    item.stEffect[2].cEffect = e2;
    item.stEffect[2].cValue = v2;
    return item;
}

} // namespace

TEST_CASE(enhance_deterministic_success_fail_protection_and_pity) {
    // Safe tier (+3 -> +4): guaranteed success even on worst roll.
    wydm::EnhanceRequest safeReq{};
    safeReq.currentLevel = 3;
    safeReq.pityCount = 0;
    safeReq.useProtection = false;
    auto safeOut = wydm::EvaluateEnhance(safeReq, 0.999);
    EXPECT_TRUE(safeOut.ok);
    EXPECT_TRUE(safeOut.succeeded);
    EXPECT_EQ(safeOut.newLevel, 4);
    EXPECT_EQ(safeOut.newPityCount, 0);
    EXPECT_FALSE(safeOut.destroyed);

    // High tier (+10 -> +11) low roll succeeds and resets pity.
    wydm::EnhanceRequest winReq{};
    winReq.currentLevel = 10;
    winReq.pityCount = 4;
    auto winOut = wydm::EvaluateEnhance(winReq, 0.01);
    EXPECT_TRUE(winOut.ok);
    EXPECT_TRUE(winOut.succeeded);
    EXPECT_EQ(winOut.newLevel, 11);
    EXPECT_EQ(winOut.newPityCount, 0);

    // High tier (+10 -> +11) high roll without protection downgrades and increments pity.
    wydm::EnhanceRequest failNoProt{};
    failNoProt.currentLevel = 10;
    failNoProt.pityCount = 2;
    failNoProt.useProtection = false;
    auto failOut = wydm::EvaluateEnhance(failNoProt, 0.99);
    EXPECT_TRUE(failOut.ok);
    EXPECT_FALSE(failOut.succeeded);
    EXPECT_EQ(failOut.newLevel, 9);
    EXPECT_EQ(failOut.newPityCount, 3);
    EXPECT_FALSE(failOut.destroyed);

    // High tier (+13 -> +14) high roll WITH protection prevents both break and downgrade.
    wydm::EnhanceRequest failWithProt{};
    failWithProt.currentLevel = 13;
    failWithProt.pityCount = 1;
    failWithProt.useProtection = true;
    auto protOut = wydm::EvaluateEnhance(failWithProt, 0.99);
    EXPECT_TRUE(protOut.ok);
    EXPECT_FALSE(protOut.succeeded);
    EXPECT_EQ(protOut.newLevel, 13);
    EXPECT_EQ(protOut.newPityCount, 2);
    EXPECT_FALSE(protOut.destroyed);

    // Pity threshold triggers guaranteed success even on roll 0.9999 and resets pity to 0.
    wydm::EnhanceRequest pityReq{};
    pityReq.currentLevel = 13;
    pityReq.pityCount = wydm::PityMaxForLevel(13);
    pityReq.useProtection = false;
    auto pityOut = wydm::EvaluateEnhance(pityReq, 0.9999);
    EXPECT_TRUE(pityOut.ok);
    EXPECT_TRUE(pityOut.succeeded);
    EXPECT_TRUE(pityOut.pityTriggered);
    EXPECT_EQ(pityOut.newLevel, 14);
    EXPECT_EQ(pityOut.newPityCount, 0);

    // Already at max level (+15) returns error.
    wydm::EnhanceRequest maxReq{};
    maxReq.currentLevel = wydm::kMaxEnhanceLevel;
    auto maxOut = wydm::EvaluateEnhance(maxReq, 0.0);
    EXPECT_FALSE(maxOut.ok);
    EXPECT_EQ(static_cast<int>(maxOut.error), static_cast<int>(wydm::EnhanceError::AlreadyMaxLevel));
}

TEST_CASE(attribute_transfer_rejects_slot_mismatch_and_insufficient_resources) {
    wydm::TransferLedger ledger;
    STRUCT_ITEM src = MakeItem(861, 11, EF_DAMAGE, 42, EF_CRITICAL, 10);
    STRUCT_ITEM dst = MakeItem(1103, 0, 0, 0, 0, 0);
    const STRUCT_ITEM srcOrig = src;
    const STRUCT_ITEM dstOrig = dst;

    int64_t gold = 500000;
    int materials = 3;

    // Cross-slot (weapon pos 64 -> helmet pos 2) rejected with zero mutation.
    wydm::TransferRequest mismatchReq{};
    mismatchReq.idempotencyKey = "tx-mismatch";
    mismatchReq.characterId = 10;
    mismatchReq.sourcePos = 64;
    mismatchReq.targetPos = 2;
    mismatchReq.sourceGrade = 2;
    mismatchReq.targetGrade = 3;
    mismatchReq.goldCost = 100000;
    mismatchReq.materialCost = 1;
    mismatchReq.sourceItem = &src;
    mismatchReq.targetItem = &dst;
    mismatchReq.playerGold = &gold;
    mismatchReq.materialCount = &materials;

    auto resMismatch = wydm::ExecuteAttributeTransfer(ledger, mismatchReq);
    EXPECT_FALSE(resMismatch.ok);
    EXPECT_EQ(static_cast<int>(resMismatch.error), static_cast<int>(wydm::TransferError::SlotMismatch));
    EXPECT_EQ(std::memcmp(&src, &srcOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(std::memcmp(&dst, &dstOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(gold, static_cast<int64_t>(500000));
    EXPECT_EQ(materials, 3);

    // Insufficient gold rejected with zero mutation.
    gold = 5000;
    mismatchReq.idempotencyKey = "tx-no-gold";
    mismatchReq.targetPos = 64;
    auto resNoGold = wydm::ExecuteAttributeTransfer(ledger, mismatchReq);
    EXPECT_FALSE(resNoGold.ok);
    EXPECT_EQ(static_cast<int>(resNoGold.error), static_cast<int>(wydm::TransferError::InsufficientGold));
    EXPECT_EQ(std::memcmp(&src, &srcOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(std::memcmp(&dst, &dstOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(gold, static_cast<int64_t>(5000));
    EXPECT_EQ(materials, 3);

    // Insufficient material rejected with zero mutation.
    gold = 500000;
    materials = 0;
    mismatchReq.idempotencyKey = "tx-no-mat";
    auto resNoMat = wydm::ExecuteAttributeTransfer(ledger, mismatchReq);
    EXPECT_FALSE(resNoMat.ok);
    EXPECT_EQ(static_cast<int>(resNoMat.error), static_cast<int>(wydm::TransferError::InsufficientMaterial));
    EXPECT_EQ(std::memcmp(&src, &srcOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(std::memcmp(&dst, &dstOrig, sizeof(STRUCT_ITEM)), 0);
}

TEST_CASE(attribute_transfer_atomic_commit_rollback_and_idempotency) {
    wydm::TransferLedger ledger;
    STRUCT_ITEM src = MakeItem(861, 12, EF_DAMAGE, 45, EF_ATTSPEED, 15);
    STRUCT_ITEM dst = MakeItem(910, 3, 0, 0, 0, 0);
    const STRUCT_ITEM srcOrig = src;
    const STRUCT_ITEM dstOrig = dst;
    int64_t gold = 500000;
    int materials = 2;

    // 1. If sidecar persistence fails (HTTP 500), full rollback occurs.
    StubEnhanceTransport failingStub;
    failingStub.statusCode = 500;
    wydm::SidecarClient failingClient(&failingStub);

    wydm::TransferRequest req{};
    req.idempotencyKey = "tx-atomic-001";
    req.characterId = 77;
    req.sourcePos = 64;
    req.targetPos = 64;
    req.sourceGrade = 2;
    req.targetGrade = 3;
    req.goldCost = 100000;
    req.materialCost = 1;
    req.sourceItem = &src;
    req.targetItem = &dst;
    req.playerGold = &gold;
    req.materialCount = &materials;
    req.sidecar = &failingClient;

    auto failRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_FALSE(failRes.ok);
    EXPECT_EQ(static_cast<int>(failRes.error), static_cast<int>(wydm::TransferError::PersistenceFailed));
    EXPECT_EQ(std::memcmp(&src, &srcOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(std::memcmp(&dst, &dstOrig, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(gold, static_cast<int64_t>(500000));
    EXPECT_EQ(materials, 2);

    // 2. With healthy sidecar (HTTP 201), atomic commit succeeds.
    StubEnhanceTransport okStub;
    okStub.statusCode = 201;
    wydm::SidecarClient okClient(&okStub);
    req.sidecar = &okClient;

    auto okRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_TRUE(okRes.ok);
    EXPECT_EQ(static_cast<int>(okRes.error), static_cast<int>(wydm::TransferError::None));
    EXPECT_EQ(dst.stEffect[0].cEffect, static_cast<unsigned char>(EF_SANC));
    EXPECT_EQ(dst.stEffect[0].cValue, static_cast<unsigned char>(12));
    EXPECT_EQ(dst.stEffect[1].cEffect, static_cast<unsigned char>(EF_DAMAGE));
    EXPECT_EQ(dst.stEffect[1].cValue, static_cast<unsigned char>(45));
    EXPECT_EQ(src.stEffect[0].cValue, static_cast<unsigned char>(0));
    EXPECT_EQ(src.stEffect[1].cEffect, static_cast<unsigned char>(0));
    EXPECT_EQ(gold, static_cast<int64_t>(400000));
    EXPECT_EQ(materials, 1);
    EXPECT_EQ(okStub.requests.size(), static_cast<size_t>(1));
    EXPECT_EQ(okStub.requests[0].path, std::string("/v1/items/enhance-transfer"));

    // 3. Replaying the exact same idempotencyKey is rejected without double-charge or double-transfer.
    const STRUCT_ITEM srcAfter = src;
    const STRUCT_ITEM dstAfter = dst;
    auto replayRes = wydm::ExecuteAttributeTransfer(ledger, req);
    EXPECT_FALSE(replayRes.ok);
    EXPECT_EQ(static_cast<int>(replayRes.error), static_cast<int>(wydm::TransferError::DuplicateIdempotencyKey));
    EXPECT_EQ(std::memcmp(&src, &srcAfter, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(std::memcmp(&dst, &dstAfter, sizeof(STRUCT_ITEM)), 0);
    EXPECT_EQ(gold, static_cast<int64_t>(400000));
    EXPECT_EQ(materials, 1);
}
