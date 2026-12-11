#pragma once

#include "WydM/AttributeTransfer.h"
#include "WydM/SidecarClient.h"

#include <cstdint>
#include <string>

struct STRUCT_ITEM;

namespace wydm {

constexpr int kSafeEnhanceLevel = 5;
constexpr int kMaxEnhanceLevel = 15;

// Item IDs for WYD M V2 enhancement stone and protection scroll (compatible with 7.69 ItemList).
constexpr short kEnhanceStoneItemId = 413;       // Poeira de Lac
constexpr short kEnhanceProtectionItemId = 3140; // Protection Scroll

enum class EnhanceError : uint8_t {
    None = 0,
    InvalidLevel = 1,
    AlreadyMaxLevel = 2,
    InvalidRoll = 3,
};

struct EnhanceRequest {
    int currentLevel = 0;
    int pityCount = 0;
    bool useProtection = false;
};

struct EnhanceOutcome {
    bool ok = false;
    EnhanceError error = EnhanceError::None;
    bool succeeded = false;
    bool pityTriggered = false;
    bool destroyed = false;
    int newLevel = 0;
    int newPityCount = 0;
    double appliedSuccessRate = 0.0;
};

enum class EnhanceV2Error : uint8_t {
    None = 0,
    InvalidArguments = 1,
    DuplicateIdempotencyKey = 2,
    NotEnhanceable = 3,
    AlreadyMaxLevel = 4,
    InsufficientGold = 5,
    InsufficientStone = 6,
    InsufficientProtection = 7,
    NoEffectSlotAvailable = 8,
    PersistenceFailed = 9,
};

struct EnhanceV2Request {
    std::string idempotencyKey;
    int64_t characterId = 0;
    int itemPos = 0;
    int64_t goldCost = 50000;
    int stoneCost = 1;
    bool useProtection = false;

    STRUCT_ITEM* item = nullptr;
    int64_t* playerGold = nullptr;
    int* stoneCount = nullptr;
    int* protectionCount = nullptr;
    int* pityCounter = nullptr;
    SidecarClient* sidecar = nullptr;
};

struct EnhanceV2Result {
    bool ok = false;
    EnhanceV2Error error = EnhanceV2Error::None;
    bool succeeded = false;
    bool destroyed = false;
    int previousLevel = 0;
    int newLevel = 0;
    int newPityCount = 0;
};

int DecodeItemSanc(const STRUCT_ITEM& item) noexcept;
bool EncodeItemSanc(STRUCT_ITEM& item, int sancLevel) noexcept;

double SuccessRateForLevel(int currentLevel) noexcept;
int PityMaxForLevel(int currentLevel) noexcept;
EnhanceOutcome EvaluateEnhance(const EnhanceRequest& req, double roll01) noexcept;
EnhanceV2Result ExecuteEnhanceV2(TransferLedger& ledger, const EnhanceV2Request& req, double roll01);

} // namespace wydm
