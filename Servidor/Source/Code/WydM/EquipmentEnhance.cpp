#include "WydM/EquipmentEnhance.h"

#include "Basedef.h"
#include "ItemEffect.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wydm {

static_assert(kEnhanceConfigLevelCount == kMaxEnhanceLevel,
              "EnhanceConfig level count must match kMaxEnhanceLevel");

namespace {

bool IsSancSlotEffect(unsigned char ef) noexcept {
    return ef == EF_SANC || (ef >= 116 && ef <= 125);
}

unsigned char EncodeRawSancByte(int sancLevel) noexcept {
    if (sancLevel <= 0) {
        return 0;
    }
    if (sancLevel <= 9) {
        return static_cast<unsigned char>(sancLevel);
    }
    switch (sancLevel) {
        case 10: return 230;
        case 11: return 234;
        case 12: return 238;
        case 13: return 242;
        case 14: return 246;
        default: return 250; // +15
    }
}

} // namespace

int DecodeItemSanc(const STRUCT_ITEM& item) noexcept {
    if (item.sIndex >= 2330 && item.sIndex < 2390) {
        return 0;
    }
    unsigned char raw = 0;
    bool found = false;
    for (int i = 0; i < 3; ++i) {
        if (item.stEffect[i].cEffect >= 116 && item.stEffect[i].cEffect <= 125) {
            raw = item.stEffect[i].cValue;
            found = true;
            break;
        }
    }
    if (!found) {
        for (int i = 0; i < 3; ++i) {
            if (item.stEffect[i].cEffect == EF_SANC) {
                raw = item.stEffect[i].cValue;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        return 0;
    }
    const int isanc = static_cast<int>(raw);
    if (isanc == 9) return 9;
    if (isanc >= 230 && isanc <= 233) return 10;
    if (isanc >= 234 && isanc <= 237) return 11;
    if (isanc >= 238 && isanc <= 241) return 12;
    if (isanc >= 242 && isanc <= 245) return 13;
    if (isanc >= 246 && isanc <= 249) return 14;
    if (isanc >= 250 && isanc <= 253) return 15;
    return isanc % 10;
}

bool EncodeItemSanc(STRUCT_ITEM& item, int sancLevel) noexcept {
    if (sancLevel < 0 || sancLevel > kMaxEnhanceLevel) {
        return false;
    }
    const unsigned char raw = EncodeRawSancByte(sancLevel);
    for (int i = 0; i < 3; ++i) {
        if (IsSancSlotEffect(item.stEffect[i].cEffect)) {
            item.stEffect[i].cValue = raw;
            return true;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (item.stEffect[i].cEffect == 0 && item.stEffect[i].cValue == 0) {
            item.stEffect[i].cEffect = EF_SANC;
            item.stEffect[i].cValue = raw;
            return true;
        }
    }
    return false;
}

double SuccessRateForLevel(int currentLevel, const EnhanceConfig& config) noexcept {
    const EnhanceLevelRule* rule = config.LevelRule(currentLevel);
    if (rule == nullptr) {
        return 0.0;
    }
    return rule->successRate;
}

double SuccessRateForLevel(int currentLevel) noexcept {
    return SuccessRateForLevel(currentLevel, ActiveEnhanceConfig());
}

int PityMaxForLevel(int currentLevel, const EnhanceConfig& config) noexcept {
    const EnhanceLevelRule* rule = config.LevelRule(currentLevel);
    if (rule == nullptr) {
        return (currentLevel <= config.enhance.safeLevel) ? 1 : 10;
    }
    return rule->pityMax;
}

int PityMaxForLevel(int currentLevel) noexcept {
    return PityMaxForLevel(currentLevel, ActiveEnhanceConfig());
}

int64_t GoldCostForLevel(int currentLevel, const EnhanceConfig& config) noexcept {
    const EnhanceLevelRule* rule = config.LevelRule(currentLevel);
    if (rule == nullptr) {
        return 0;
    }
    return rule->goldCost;
}

int64_t GoldCostForLevel(int currentLevel) noexcept {
    return GoldCostForLevel(currentLevel, ActiveEnhanceConfig());
}

int MaterialCostForLevel(int currentLevel, const EnhanceConfig& config) noexcept {
    const EnhanceLevelRule* rule = config.LevelRule(currentLevel);
    if (rule == nullptr) {
        return 0;
    }
    return rule->materialCost;
}

int MaterialCostForLevel(int currentLevel) noexcept {
    return MaterialCostForLevel(currentLevel, ActiveEnhanceConfig());
}

EnhanceOutcome EvaluateEnhance(const EnhanceRequest& req, double roll01, const EnhanceConfig& config) noexcept {
    EnhanceOutcome out{};
    if (req.currentLevel < 0) {
        out.error = EnhanceError::InvalidLevel;
        return out;
    }
    if (req.currentLevel >= kMaxEnhanceLevel) {
        out.error = EnhanceError::AlreadyMaxLevel;
        out.newLevel = req.currentLevel;
        out.newPityCount = std::max(0, req.pityCount);
        return out;
    }
    if (std::isnan(roll01) || roll01 < 0.0 || roll01 >= 1.0) {
        out.error = EnhanceError::InvalidRoll;
        return out;
    }

    const int pityCount = std::max(0, req.pityCount);
    const int pityMax = PityMaxForLevel(req.currentLevel, config);
    const double rate = SuccessRateForLevel(req.currentLevel, config);

    out.ok = true;
    out.appliedSuccessRate = rate;

    if (pityCount >= pityMax) {
        out.succeeded = true;
        out.pityTriggered = true;
        out.newLevel = req.currentLevel + 1;
        out.newPityCount = 0;
        return out;
    }

    if (roll01 < rate) {
        out.succeeded = true;
        out.newLevel = req.currentLevel + 1;
        out.newPityCount = 0;
        return out;
    }

    out.succeeded = false;
    out.newPityCount = pityCount + 1;
    if (req.useProtection || req.currentLevel <= config.enhance.safeLevel) {
        out.newLevel = req.currentLevel;
        out.destroyed = false;
    } else if (req.currentLevel >= config.enhance.breakStartLevel) {
        out.newLevel = 0;
        out.destroyed = true;
    } else {
        out.newLevel = std::max(config.enhance.safeLevel, req.currentLevel - 1);
        out.destroyed = false;
    }
    return out;
}

EnhanceOutcome EvaluateEnhance(const EnhanceRequest& req, double roll01) noexcept {
    return EvaluateEnhance(req, roll01, ActiveEnhanceConfig());
}

EnhanceV2Result ExecuteEnhanceV2(TransferLedger& ledger,
                                 const EnhanceV2Request& req,
                                 double roll01,
                                 const EnhanceConfig& config) {
    EnhanceV2Result res{};
    if (req.idempotencyKey.empty() ||
        req.item == nullptr ||
        req.playerGold == nullptr ||
        req.stoneCount == nullptr ||
        req.pityCounter == nullptr ||
        req.item->sIndex <= 0 ||
        (!req.useConfigCosts && (req.goldCost < 0 || req.stoneCost < 0))) {
        res.error = EnhanceV2Error::InvalidArguments;
        return res;
    }
    if (ledger.HasKey(req.idempotencyKey)) {
        res.error = EnhanceV2Error::DuplicateIdempotencyKey;
        return res;
    }
    if (req.itemPos <= 0 || (req.item->sIndex >= 2330 && req.item->sIndex < 2390)) {
        res.error = EnhanceV2Error::NotEnhanceable;
        return res;
    }
    const int curLevel = DecodeItemSanc(*req.item);
    if (curLevel >= kMaxEnhanceLevel) {
        res.error = EnhanceV2Error::AlreadyMaxLevel;
        return res;
    }

    const int64_t effectiveGoldCost = req.useConfigCosts ? GoldCostForLevel(curLevel, config) : req.goldCost;
    const int effectiveStoneCost = req.useConfigCosts ? MaterialCostForLevel(curLevel, config) : req.stoneCost;
    if (effectiveGoldCost < 0 || effectiveStoneCost < 0) {
        res.error = EnhanceV2Error::InvalidArguments;
        return res;
    }

    if (*req.playerGold < effectiveGoldCost) {
        res.error = EnhanceV2Error::InsufficientGold;
        return res;
    }
    if (*req.stoneCount < effectiveStoneCost) {
        res.error = EnhanceV2Error::InsufficientStone;
        return res;
    }
    if (req.useProtection && (req.protectionCount == nullptr || *req.protectionCount < 1)) {
        res.error = EnhanceV2Error::InsufficientProtection;
        return res;
    }

    const STRUCT_ITEM itemBackup = *req.item;
    const int64_t goldBackup = *req.playerGold;
    const int stoneBackup = *req.stoneCount;
    const int protBackup = (req.protectionCount != nullptr) ? *req.protectionCount : 0;
    const int pityBackup = *req.pityCounter;

    EnhanceRequest evalReq{curLevel, pityBackup, req.useProtection};
    EnhanceOutcome eval = EvaluateEnhance(evalReq, roll01, config);
    if (!eval.ok) {
        res.error = EnhanceV2Error::InvalidArguments;
        return res;
    }

    STRUCT_ITEM staged = itemBackup;
    if (eval.destroyed) {
        std::memset(&staged, 0, sizeof(STRUCT_ITEM));
    } else if (!EncodeItemSanc(staged, eval.newLevel)) {
        res.error = EnhanceV2Error::NoEffectSlotAvailable;
        return res;
    }

    if (req.sidecar != nullptr && req.characterId > 0) {
        EnhanceTransferSyncPayload sync{};
        sync.idempotencyKey = req.idempotencyKey;
        sync.characterId = req.characterId;
        sync.sourceEnhanceLevel = static_cast<int16_t>(curLevel);
        sync.targetEnhanceLevel = static_cast<int16_t>(eval.newLevel);
        sync.pityCounter = eval.newPityCount;
        sync.status = eval.succeeded ? "enhance_success" : (eval.destroyed ? "enhance_destroyed" : "enhance_failed");
        SidecarResult sr = req.sidecar->RecordEnhanceTransfer(sync);
        if (!sr.ok) {
            *req.item = itemBackup;
            *req.playerGold = goldBackup;
            *req.stoneCount = stoneBackup;
            if (req.protectionCount != nullptr) {
                *req.protectionCount = protBackup;
            }
            *req.pityCounter = pityBackup;
            res.error = sr.duplicateConflict
                ? EnhanceV2Error::DuplicateIdempotencyKey
                : EnhanceV2Error::PersistenceFailed;
            return res;
        }
    }

    *req.item = staged;
    *req.playerGold = goldBackup - effectiveGoldCost;
    *req.stoneCount = stoneBackup - effectiveStoneCost;
    if (req.useProtection && req.protectionCount != nullptr) {
        *req.protectionCount = protBackup - 1;
    }
    *req.pityCounter = eval.newPityCount;
    ledger.RecordKey(req.idempotencyKey);

    res.ok = true;
    res.error = EnhanceV2Error::None;
    res.succeeded = eval.succeeded;
    res.destroyed = eval.destroyed;
    res.previousLevel = curLevel;
    res.newLevel = eval.newLevel;
    res.newPityCount = eval.newPityCount;
    return res;
}

EnhanceV2Result ExecuteEnhanceV2(TransferLedger& ledger, const EnhanceV2Request& req, double roll01) {
    return ExecuteEnhanceV2(ledger, req, roll01, ActiveEnhanceConfig());
}

} // namespace wydm
