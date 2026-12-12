#include "WydM/AttributeTransfer.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/EquipmentEnhance.h"

#include <cstring>

namespace wydm {

namespace {

bool HasAnyEffect(const STRUCT_ITEM& item) noexcept {
    for (int i = 0; i < 3; ++i) {
        if (item.stEffect[i].cEffect != 0 || item.stEffect[i].cValue != 0) {
            return true;
        }
    }
    return false;
}

} // namespace

bool TransferLedger::HasKey(const std::string& key) const {
    return keys_.find(key) != keys_.end();
}

void TransferLedger::RecordKey(const std::string& key) {
    keys_.insert(key);
}

bool IsAllowedTransferCatalyst(short itemIndex, const EnhanceConfig& config) noexcept {
    return config.IsAllowedTransferCatalyst(itemIndex);
}

bool IsAllowedTransferCatalyst(short itemIndex) noexcept {
    return IsAllowedTransferCatalyst(itemIndex, ActiveEnhanceConfig());
}

TransferResult ExecuteAttributeTransfer(TransferLedger& ledger,
                                        const TransferRequest& req,
                                        const EnhanceConfig& config) {
    TransferResult res{};

    const int64_t effectiveGoldCost = req.useConfigCosts ? config.transfer.goldCost : req.goldCost;
    const int effectiveMaterialCost = req.useConfigCosts ? config.transfer.materialCost : req.materialCost;

    if (req.idempotencyKey.empty() ||
        req.sourceItem == nullptr ||
        req.targetItem == nullptr ||
        req.playerGold == nullptr ||
        req.materialCount == nullptr ||
        req.sourceItem->sIndex <= 0 ||
        req.targetItem->sIndex <= 0 ||
        effectiveGoldCost < 0 ||
        effectiveMaterialCost < 0) {
        res.error = TransferError::InvalidArguments;
        return res;
    }

    if (req.sourceItem == req.targetItem ||
        (req.materialItem != nullptr &&
         (req.materialItem == req.sourceItem || req.materialItem == req.targetItem))) {
        res.error = TransferError::SlotAliasing;
        return res;
    }

    if (req.validateCatalyst &&
        (req.materialItem == nullptr || !IsAllowedTransferCatalyst(req.materialItem->sIndex, config))) {
        res.error = TransferError::InvalidMaterial;
        return res;
    }

    if (ledger.HasKey(req.idempotencyKey)) {
        res.error = TransferError::DuplicateIdempotencyKey;
        return res;
    }

    if (req.sourcePos <= 0 || req.sourcePos != req.targetPos) {
        res.error = TransferError::SlotMismatch;
        return res;
    }

    if (req.targetGrade < req.sourceGrade) {
        res.error = TransferError::TargetGradeTooLow;
        return res;
    }

    if (*req.playerGold < effectiveGoldCost) {
        res.error = TransferError::InsufficientGold;
        return res;
    }

    if (*req.materialCount < effectiveMaterialCost) {
        res.error = TransferError::InsufficientMaterial;
        return res;
    }

    if (!HasAnyEffect(*req.sourceItem)) {
        res.error = TransferError::NoTransferableState;
        return res;
    }

    const int decodedSrcLevel = DecodeItemSanc(*req.sourceItem);
    if (decodedSrcLevel < config.transfer.minSourceEnhanceLevel) {
        res.error = TransferError::SourceLevelTooLow;
        return res;
    }

    const STRUCT_ITEM srcBackup = *req.sourceItem;
    const STRUCT_ITEM dstBackup = *req.targetItem;
    const int64_t goldBackup = *req.playerGold;
    const int materialBackup = *req.materialCount;

    const int16_t srcLevel = static_cast<int16_t>(decodedSrcLevel);

    STRUCT_ITEM stagedTarget = dstBackup;
    std::memcpy(stagedTarget.stEffect, srcBackup.stEffect, sizeof(stagedTarget.stEffect));

    STRUCT_ITEM stagedSource = srcBackup;
    std::memset(stagedSource.stEffect, 0, sizeof(stagedSource.stEffect));

    if (req.sidecar != nullptr) {
        EnhanceTransferSyncPayload sync{};
        sync.idempotencyKey = req.idempotencyKey;
        sync.characterId = req.characterId;
        sync.sourceEnhanceLevel = srcLevel;
        sync.targetEnhanceLevel = srcLevel;
        sync.pityCounter = 0;
        sync.status = "completed";
        for (int i = 0; i < 3; ++i) {
            if (stagedTarget.stEffect[i].cEffect != 0) {
                sync.transferredAttrs.emplace_back(
                    "ef_" + std::to_string(static_cast<int>(stagedTarget.stEffect[i].cEffect)),
                    static_cast<int>(stagedTarget.stEffect[i].cValue));
            }
        }
        SidecarResult syncRes = req.sidecar->RecordEnhanceTransfer(sync);
        if (!syncRes.ok) {
            *req.sourceItem = srcBackup;
            *req.targetItem = dstBackup;
            *req.playerGold = goldBackup;
            *req.materialCount = materialBackup;
            res.error = syncRes.duplicateConflict
                ? TransferError::DuplicateIdempotencyKey
                : TransferError::PersistenceFailed;
            return res;
        }
    }

    *req.sourceItem = stagedSource;
    *req.targetItem = stagedTarget;
    *req.playerGold = goldBackup - effectiveGoldCost;
    *req.materialCount = materialBackup - effectiveMaterialCost;
    ledger.RecordKey(req.idempotencyKey);

    res.ok = true;
    res.error = TransferError::None;
    res.transferredEnhanceLevel = srcLevel;
    return res;
}

TransferResult ExecuteAttributeTransfer(TransferLedger& ledger, const TransferRequest& req) {
    return ExecuteAttributeTransfer(ledger, req, ActiveEnhanceConfig());
}

} // namespace wydm
