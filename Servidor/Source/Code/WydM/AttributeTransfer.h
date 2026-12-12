#pragma once

#include "WydM/EnhanceConfig.h"
#include "WydM/SidecarClient.h"

#include <cstdint>
#include <string>
#include <unordered_set>

struct STRUCT_ITEM;

namespace wydm {

constexpr short kTransferCatalystItemId = 413; // Poeira de Lac / Transfer catalyst

enum class TransferError : uint8_t {
    None = 0,
    InvalidArguments = 1,
    DuplicateIdempotencyKey = 2,
    SlotMismatch = 3,
    TargetGradeTooLow = 4,
    InsufficientGold = 5,
    InsufficientMaterial = 6,
    NoTransferableState = 7,
    PersistenceFailed = 8,
    SlotAliasing = 9,
    InvalidMaterial = 10,
    SourceLevelTooLow = 11,
};

struct TransferRequest {
    std::string idempotencyKey;
    int64_t characterId = 0;
    int sourcePos = 0;
    int targetPos = 0;
    int sourceGrade = 0;
    int targetGrade = 0;
    int64_t goldCost = 0;
    int materialCost = 0;
    bool validateCatalyst = false;
    bool useConfigCosts = false;

    STRUCT_ITEM* sourceItem = nullptr;
    STRUCT_ITEM* targetItem = nullptr;
    STRUCT_ITEM* materialItem = nullptr;
    int64_t* playerGold = nullptr;
    int* materialCount = nullptr;
    SidecarClient* sidecar = nullptr;
};

struct TransferResult {
    bool ok = false;
    TransferError error = TransferError::None;
    int16_t transferredEnhanceLevel = 0;
};

class TransferLedger {
public:
    bool HasKey(const std::string& key) const;
    void RecordKey(const std::string& key);

private:
    std::unordered_set<std::string> keys_;
};

bool IsAllowedTransferCatalyst(short itemIndex, const EnhanceConfig& config) noexcept;
bool IsAllowedTransferCatalyst(short itemIndex) noexcept;
TransferResult ExecuteAttributeTransfer(TransferLedger& ledger,
                                        const TransferRequest& req,
                                        const EnhanceConfig& config);
TransferResult ExecuteAttributeTransfer(TransferLedger& ledger, const TransferRequest& req);

} // namespace wydm
