#include "test_runner.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/AttributeTransfer.h"
#include "WydM/EnhanceConfig.h"
#include "WydM/EquipmentEnhance.h"
#include "WydM/SidecarClient.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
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

namespace {

std::string RepoPath(const char* relPath) {
#ifdef OPENWYD_REPO_ROOT
    return std::string(OPENWYD_REPO_ROOT) + "/" + relPath;
#else
    return std::string(relPath);
#endif
}

struct ScopedTempFile {
    std::filesystem::path path;

    ScopedTempFile(const std::string& filename, const std::string& content) {
        std::filesystem::path dir = "/tmp/opencode";
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec)) {
            dir = std::filesystem::temp_directory_path(ec);
        }
        path = dir / filename;
        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        ofs << content;
    }

    ~ScopedTempFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

struct ScopedActiveEnhanceConfig {
    explicit ScopedActiveEnhanceConfig(wydm::EnhanceConfig cfg) {
        wydm::SetActiveEnhanceConfig(std::move(cfg));
    }
    ~ScopedActiveEnhanceConfig() {
        wydm::ResetActiveEnhanceConfig();
    }
};

std::string MakeValidConfigJson(
    double level6Rate = 0.75,
    int level6Pity = 4,
    int64_t level6Gold = 50000,
    int level6Mat = 1,
    int safeLevel = 5,
    int breakStartLevel = 12,
    int stoneItemId = 413,
    const std::string& protectionIds = "[3140]",
    int64_t transferGold = 100000,
    int transferMat = 1,
    int transferMinLevel = 0,
    const std::string& catalystIds = "[413, 3140]",
    int levelCount = 15) {
    static constexpr double kDefaultRates[15] = {
        1.00, 1.00, 1.00, 1.00, 1.00, 1.00,
        0.75, 0.65, 0.55, 0.45, 0.35,
        0.25, 0.18, 0.12, 0.08
    };
    static constexpr int kDefaultPity[15] = {
        1, 1, 1, 1, 1, 1,
        4, 4, 4, 4,
        6, 6,
        10, 10, 10
    };

    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"version\": 1,\n";
    oss << "  \"enhance\": {\n";
    oss << "    \"safeLevel\": " << safeLevel << ",\n";
    oss << "    \"breakStartLevel\": " << breakStartLevel << ",\n";
    oss << "    \"stoneItemId\": " << stoneItemId << ",\n";
    oss << "    \"protectionItemIds\": " << protectionIds << ",\n";
    oss << "    \"levels\": [\n";
    for (int i = 0; i < levelCount; ++i) {
        const double rate = (i == 6) ? level6Rate : kDefaultRates[i % 15];
        const int pity = (i == 6) ? level6Pity : kDefaultPity[i % 15];
        const int64_t gold = (i == 6) ? level6Gold : 50000;
        const int mat = (i == 6) ? level6Mat : 1;
        oss << "      {\"level\": " << i
            << ", \"successRate\": " << rate
            << ", \"pityMax\": " << pity
            << ", \"goldCost\": " << gold
            << ", \"materialCost\": " << mat << "}";
        if (i + 1 < levelCount) {
            oss << ",";
        }
        oss << "\n";
    }
    oss << "    ]\n";
    oss << "  },\n";
    oss << "  \"transfer\": {\n";
    oss << "    \"goldCost\": " << transferGold << ",\n";
    oss << "    \"materialCost\": " << transferMat << ",\n";
    oss << "    \"minSourceEnhanceLevel\": " << transferMinLevel << ",\n";
    oss << "    \"allowedCatalystItemIds\": " << catalystIds << "\n";
    oss << "  }\n";
    oss << "}\n";
    return oss.str();
}

} // namespace

TEST_CASE(enhance_config_loads_shipped_json_and_matches_phase04_defaults) {
    const std::string path = RepoPath("Servidor/Data/TMSrv/Config/wydm_enhance.json");
    auto loaded = wydm::EnhanceConfig::LoadFromJsonFile(path);
    EXPECT_TRUE(loaded.has_value());
    if (!loaded.has_value()) {
        return;
    }

    const wydm::EnhanceConfig defaults = wydm::EnhanceConfig::Defaults();
    EXPECT_EQ(loaded->enhance.safeLevel, defaults.enhance.safeLevel);
    EXPECT_EQ(loaded->enhance.breakStartLevel, defaults.enhance.breakStartLevel);
    EXPECT_EQ(loaded->enhance.stoneItemId, defaults.enhance.stoneItemId);
    EXPECT_EQ(loaded->enhance.protectionItemIds.size(), defaults.enhance.protectionItemIds.size());
    EXPECT_TRUE(loaded->IsAllowedProtectionItem(wydm::kEnhanceProtectionItemId));

    for (int lvl = 0; lvl < wydm::kMaxEnhanceLevel; ++lvl) {
        EXPECT_TRUE(std::fabs(loaded->enhance.levels[lvl].successRate - defaults.enhance.levels[lvl].successRate) < 1e-9);
        EXPECT_EQ(loaded->enhance.levels[lvl].pityMax, defaults.enhance.levels[lvl].pityMax);
        EXPECT_EQ(loaded->enhance.levels[lvl].goldCost, defaults.enhance.levels[lvl].goldCost);
        EXPECT_EQ(loaded->enhance.levels[lvl].materialCost, defaults.enhance.levels[lvl].materialCost);
    }

    EXPECT_EQ(loaded->transfer.goldCost, defaults.transfer.goldCost);
    EXPECT_EQ(loaded->transfer.materialCost, defaults.transfer.materialCost);
    EXPECT_EQ(loaded->transfer.minSourceEnhanceLevel, defaults.transfer.minSourceEnhanceLevel);
    EXPECT_TRUE(loaded->IsAllowedTransferCatalyst(wydm::kTransferCatalystItemId));
    EXPECT_TRUE(loaded->IsAllowedTransferCatalyst(wydm::kEnhanceProtectionItemId));
}

TEST_CASE(enhance_config_rejects_missing_malformed_and_out_of_range_values) {
    // Missing file returns nullopt, LoadOrDefault falls back to Defaults().
    const std::string missingPath = "/tmp/opencode/nonexistent_wydm_enhance_config_99999.json";
    EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(missingPath).has_value());
    const wydm::EnhanceConfig fallbackMissing = wydm::EnhanceConfig::LoadOrDefault(missingPath);
    EXPECT_EQ(fallbackMissing.transfer.goldCost, wydm::EnhanceConfig::Defaults().transfer.goldCost);

    // Malformed JSON and empty file.
    {
        ScopedTempFile f("wydm_test_malformed.json", "{ broken json");
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
        auto fb = wydm::EnhanceConfig::LoadOrDefault(f.path.string());
        EXPECT_EQ(fb.enhance.stoneItemId, wydm::kEnhanceStoneItemId);
    }
    {
        ScopedTempFile f("wydm_test_empty.json", "");
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_non_object.json", "[1, 2, 3]");
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Out-of-range success rates (< 0.0 and > 1.0).
    {
        ScopedTempFile f("wydm_test_neg_rate.json", MakeValidConfigJson(-0.01));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_over_rate.json", MakeValidConfigJson(1.01));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Pity < 1.
    {
        ScopedTempFile f("wydm_test_zero_pity.json", MakeValidConfigJson(0.75, 0));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_neg_pity.json", MakeValidConfigJson(0.75, -3));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Negative gold/material costs for enhance and transfer.
    {
        ScopedTempFile f("wydm_test_neg_enh_gold.json", MakeValidConfigJson(0.75, 4, -1, 1));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_neg_enh_mat.json", MakeValidConfigJson(0.75, 4, 50000, -1));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_neg_tx_gold.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", -10, 1));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_neg_tx_mat.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, -1));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Invalid protection / stone / catalyst item IDs (0, negative, >= 6500, empty).
    {
        ScopedTempFile f("wydm_test_bad_stone.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 6500));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_bad_prot_zero.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[0]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_bad_prot_high.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[6500]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_empty_prot.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_bad_cat_neg.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, 0, "[-1]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_bad_cat_high.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, 0, "[6500]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_empty_cat.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, 0, "[]"));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Missing level entries and invalid minSourceEnhanceLevel.
    {
        ScopedTempFile f("wydm_test_short_levels.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, 0, "[413]", 14));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_bad_min_lvl.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, -1));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        ScopedTempFile f("wydm_test_over_min_lvl.json", MakeValidConfigJson(0.75, 4, 50000, 1, 5, 12, 413, "[3140]", 100000, 1, 16));
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }

    // Duplicate level entry (two level 0s, missing level 1) and float-for-int rejected.
    {
        std::string dupJson = MakeValidConfigJson();
        const size_t pos = dupJson.find("\"level\": 1,");
        EXPECT_TRUE(pos != std::string::npos);
        if (pos != std::string::npos) {
            dupJson.replace(pos, std::string("\"level\": 1,").size(), "\"level\": 0,");
        }
        ScopedTempFile f("wydm_test_dup_level.json", dupJson);
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
    {
        std::string floatPityJson = MakeValidConfigJson();
        const size_t pos = floatPityJson.find("\"pityMax\": 4");
        EXPECT_TRUE(pos != std::string::npos);
        if (pos != std::string::npos) {
            floatPityJson.replace(pos, std::string("\"pityMax\": 4").size(), "\"pityMax\": 4.5");
        }
        ScopedTempFile f("wydm_test_float_pity.json", floatPityJson);
        EXPECT_FALSE(wydm::EnhanceConfig::LoadFromJsonFile(f.path.string()).has_value());
    }
}

TEST_CASE(enhance_uses_custom_config_rates_pity_costs_and_protection_ids) {
    const std::string customJson = MakeValidConfigJson(
        /*level6Rate=*/0.90,
        /*level6Pity=*/2,
        /*level6Gold=*/123456,
        /*level6Mat=*/3,
        /*safeLevel=*/3,
        /*breakStartLevel=*/10,
        /*stoneItemId=*/413,
        /*protectionIds=*/"[3140, 3199]");
    ScopedTempFile f("wydm_test_custom_enhance.json", customJson);

    auto loaded = wydm::EnhanceConfig::LoadFromJsonFile(f.path.string());
    EXPECT_TRUE(loaded.has_value());
    if (!loaded.has_value()) {
        return;
    }

    ScopedActiveEnhanceConfig activeGuard(*loaded);

    EXPECT_TRUE(std::fabs(wydm::SuccessRateForLevel(6) - 0.90) < 1e-9);
    EXPECT_EQ(wydm::PityMaxForLevel(6), 2);
    EXPECT_EQ(wydm::GoldCostForLevel(6), static_cast<int64_t>(123456));
    EXPECT_EQ(wydm::MaterialCostForLevel(6), 3);
    EXPECT_TRUE(wydm::ActiveEnhanceConfig().IsAllowedProtectionItem(3199));
    EXPECT_FALSE(wydm::ActiveEnhanceConfig().IsAllowedProtectionItem(400));

    // Roll 0.85 succeeds under custom 0.90 rate (would fail under default 0.75).
    wydm::EnhanceRequest rateReq{6, 0, false};
    auto rateOut = wydm::EvaluateEnhance(rateReq, 0.85);
    EXPECT_TRUE(rateOut.ok);
    EXPECT_TRUE(rateOut.succeeded);
    EXPECT_EQ(rateOut.newLevel, 7);

    // Pity threshold 2 triggers guaranteed success at level 6 (default is 4).
    wydm::EnhanceRequest pityReq{6, 2, false};
    auto pityOut = wydm::EvaluateEnhance(pityReq, 0.99);
    EXPECT_TRUE(pityOut.ok);
    EXPECT_TRUE(pityOut.succeeded);
    EXPECT_TRUE(pityOut.pityTriggered);
    EXPECT_EQ(pityOut.newLevel, 7);

    // Custom breakStartLevel = 10 causes break on +10 fail without protection.
    wydm::EnhanceRequest breakReq{10, 0, false};
    auto breakOut = wydm::EvaluateEnhance(breakReq, 0.99);
    EXPECT_TRUE(breakOut.ok);
    EXPECT_FALSE(breakOut.succeeded);
    EXPECT_TRUE(breakOut.destroyed);
    EXPECT_EQ(breakOut.newLevel, 0);

    // ExecuteEnhanceV2 with useConfigCosts=true enforces custom level-6 gold/material fees.
    wydm::TransferLedger ledger;
    STRUCT_ITEM item = MakeItem(861, 6, EF_DAMAGE, 30, 0, 0);
    int64_t gold = 100000; // Less than custom 123456
    int stones = 5;
    int prot = 1;
    int pity = 0;

    wydm::EnhanceV2Request req{};
    req.idempotencyKey = "custom-enh-low-gold";
    req.characterId = 500;
    req.itemPos = 64;
    req.useConfigCosts = true;
    req.item = &item;
    req.playerGold = &gold;
    req.stoneCount = &stones;
    req.protectionCount = &prot;
    req.pityCounter = &pity;

    auto lowGoldRes = wydm::ExecuteEnhanceV2(ledger, req, 0.10);
    EXPECT_FALSE(lowGoldRes.ok);
    EXPECT_EQ(static_cast<int>(lowGoldRes.error), static_cast<int>(wydm::EnhanceV2Error::InsufficientGold));

    // Sufficient gold, insufficient stones (2 < custom 3).
    gold = 200000;
    stones = 2;
    req.idempotencyKey = "custom-enh-low-stone";
    auto lowStoneRes = wydm::ExecuteEnhanceV2(ledger, req, 0.10);
    EXPECT_FALSE(lowStoneRes.ok);
    EXPECT_EQ(static_cast<int>(lowStoneRes.error), static_cast<int>(wydm::EnhanceV2Error::InsufficientStone));

    // Sufficient gold and stones deducts custom 123456 gold and 3 stones.
    stones = 5;
    req.idempotencyKey = "custom-enh-ok";
    auto okRes = wydm::ExecuteEnhanceV2(ledger, req, 0.85);
    EXPECT_TRUE(okRes.ok);
    EXPECT_TRUE(okRes.succeeded);
    EXPECT_EQ(okRes.newLevel, 7);
    EXPECT_EQ(gold, static_cast<int64_t>(200000 - 123456));
    EXPECT_EQ(stones, 2);
}

TEST_CASE(attribute_transfer_uses_custom_config_fees_catalysts_and_min_level) {
    const std::string customJson = MakeValidConfigJson(
        /*level6Rate=*/0.75,
        /*level6Pity=*/4,
        /*level6Gold=*/50000,
        /*level6Mat=*/1,
        /*safeLevel=*/5,
        /*breakStartLevel=*/12,
        /*stoneItemId=*/413,
        /*protectionIds=*/"[3140]",
        /*transferGold=*/250000,
        /*transferMat=*/2,
        /*transferMinLevel=*/7,
        /*catalystIds=*/"[3200, 3201]");
    ScopedTempFile f("wydm_test_custom_transfer.json", customJson);

    auto loaded = wydm::EnhanceConfig::LoadFromJsonFile(f.path.string());
    EXPECT_TRUE(loaded.has_value());
    if (!loaded.has_value()) {
        return;
    }

    EXPECT_TRUE(wydm::IsAllowedTransferCatalyst(3200, *loaded));
    EXPECT_TRUE(wydm::IsAllowedTransferCatalyst(3201, *loaded));
    EXPECT_FALSE(wydm::IsAllowedTransferCatalyst(413, *loaded));

    wydm::TransferLedger ledger;
    STRUCT_ITEM src = MakeItem(861, 6, EF_DAMAGE, 40, 0, 0); // +6 < minSourceEnhanceLevel (7)
    STRUCT_ITEM dst = MakeItem(910, 0, 0, 0, 0, 0);
    STRUCT_ITEM oldCat{};
    oldCat.sIndex = 413;
    STRUCT_ITEM newCat{};
    newCat.sIndex = 3200;

    int64_t gold = 300000;
    int mats = 5;

    wydm::TransferRequest req{};
    req.idempotencyKey = "custom-tx-bad-cat";
    req.characterId = 700;
    req.sourcePos = 64;
    req.targetPos = 64;
    req.sourceGrade = 1;
    req.targetGrade = 2;
    req.useConfigCosts = true;
    req.validateCatalyst = true;
    req.sourceItem = &src;
    req.targetItem = &dst;
    req.materialItem = &oldCat;
    req.playerGold = &gold;
    req.materialCount = &mats;

    // Old catalyst 413 rejected under custom catalyst list.
    auto badCatRes = wydm::ExecuteAttributeTransfer(ledger, req, *loaded);
    EXPECT_FALSE(badCatRes.ok);
    EXPECT_EQ(static_cast<int>(badCatRes.error), static_cast<int>(wydm::TransferError::InvalidMaterial));

    // Source +6 rejected because minSourceEnhanceLevel is 7.
    req.materialItem = &newCat;
    req.idempotencyKey = "custom-tx-low-lvl";
    auto lowLvlRes = wydm::ExecuteAttributeTransfer(ledger, req, *loaded);
    EXPECT_FALSE(lowLvlRes.ok);
    EXPECT_EQ(static_cast<int>(lowLvlRes.error), static_cast<int>(wydm::TransferError::SourceLevelTooLow));
    EXPECT_EQ(gold, static_cast<int64_t>(300000));
    EXPECT_EQ(mats, 5);

    // Upgrade source to +8, test custom gold fee (250000) and material fee (2).
    EXPECT_TRUE(wydm::EncodeItemSanc(src, 8));
    gold = 200000;
    req.idempotencyKey = "custom-tx-low-gold";
    auto lowGoldRes = wydm::ExecuteAttributeTransfer(ledger, req, *loaded);
    EXPECT_FALSE(lowGoldRes.ok);
    EXPECT_EQ(static_cast<int>(lowGoldRes.error), static_cast<int>(wydm::TransferError::InsufficientGold));

    gold = 300000;
    mats = 1;
    req.idempotencyKey = "custom-tx-low-mat";
    auto lowMatRes = wydm::ExecuteAttributeTransfer(ledger, req, *loaded);
    EXPECT_FALSE(lowMatRes.ok);
    EXPECT_EQ(static_cast<int>(lowMatRes.error), static_cast<int>(wydm::TransferError::InsufficientMaterial));

    mats = 5;
    req.idempotencyKey = "custom-tx-ok";
    auto okRes = wydm::ExecuteAttributeTransfer(ledger, req, *loaded);
    EXPECT_TRUE(okRes.ok);
    EXPECT_EQ(okRes.transferredEnhanceLevel, static_cast<int16_t>(8));
    EXPECT_EQ(wydm::DecodeItemSanc(dst), 8);
    EXPECT_EQ(gold, static_cast<int64_t>(50000));
    EXPECT_EQ(mats, 3);
}
