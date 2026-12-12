#pragma once

#include "WydM/ClassSystem.h"

#include <cstdint>
#include <unordered_map>

namespace wydm {

// Transcendence skill IDs live above legacy 7.69 SkillData.bin (0..247).
constexpr int16_t kSkillTkDivineAegis    = 300;
constexpr int16_t kSkillFmAstralNova     = 301;
constexpr int16_t kSkillBmPrimalWrath    = 302;
constexpr int16_t kSkillHtPhantomVolley  = 303;
constexpr int16_t kSkillWrTitanCleave    = 304;

// Transcendence skill book item IDs: unused slots above Warrior gear (6100..6124)
// and strictly below MAX_ITEMLIST (6500).
constexpr int16_t kBookTkDivineAegis     = 6130;
constexpr int16_t kBookFmAstralNova      = 6131;
constexpr int16_t kBookBmPrimalWrath     = 6132;
constexpr int16_t kBookHtPhantomVolley   = 6133;
constexpr int16_t kBookWrTitanCleave     = 6134;

// Use high bits 16..23 of Extra.SecLearnedSkill (legacy 7.69 only uses bits 0,1,4,8).
constexpr uint32_t kTranscendenceSkillBitOffset = 16u;

enum class CastError : uint8_t {
    None = 0,
    UnknownSkill = 1,
    ClassMismatch = 2,
    ClassMasterTooLow = 3,
    NotLearned = 4,
    InsufficientMp = 5,
    OnCooldown = 6,
};

enum class UnlockError : uint8_t {
    Ok = 0,
    UnknownSkill = 1,
    ClassMismatch = 2,
    ClassMasterTooLow = 3,
    AlreadyLearned = 4,
};

enum class TranscendenceEffectKind : uint8_t {
    None = 0,
    SingleBurst = 1,
    AoeBurst = 2,
    TeamShield = 3,
    HasteBuff = 4,
    ArmorBreak = 5,
};

struct TranscendenceSkillDef {
    int16_t skillId = 0;
    CharacterClass ownerClass = CharacterClass::TK;
    int requiredClassMaster = 3; // CELESTIAL=3, CELESTIALCS=4, SCELESTIAL=5 (MORTAL=2, ARCH=1 rejected)
    int mpCost = 0;
    uint64_t cooldownMs = 0;
    int damageMultiplierPercent = 100;
    const char* name = "";
    int16_t bookItemId = 0;
    TranscendenceEffectKind effectKind = TranscendenceEffectKind::None;
    int32_t singleBurstBonusPercent = 0;
    int32_t radius = 0;
    int32_t maxTargets = 1;
    int32_t secondaryDamagePercent = 0;
    int32_t affectType = 0;
    int32_t affectValue = 0;
    int32_t affectLevel = 0;
    int32_t durationMs = 0;
    bool applyToSelf = false;
    bool applyToParty = false;
    bool applyToTargets = false;
    int32_t partyRadius = 0;
};

struct TranscendenceCombatEffect {
    bool valid = false;
    int16_t skillId = 0;
    TranscendenceEffectKind kind = TranscendenceEffectKind::None;
    int32_t radius = 0;
    int32_t maxTargets = 1;
    int32_t effectiveTargets = 1;
    int32_t primaryDamage = 0;
    int32_t secondaryDamage = 0;
    int32_t secondaryDamagePercent = 0;
    int32_t totalDamage = 0;
    int32_t affectType = 0;
    int32_t affectValue = 0;
    int32_t affectLevel = 0;
    int32_t durationMs = 0;
    int32_t durationTicks = 0;
    bool applyToSelf = false;
    bool applyToParty = false;
    bool applyToTargets = false;
    int32_t partyRadius = 0;
    int32_t armorBreakPercent = 0;
    int32_t shieldAcBonus = 0;
    int32_t hasteRunBonus = 0;
};

struct TranscendenceCastContext {
    CharacterClass characterClass = CharacterClass::TK;
    int classMaster = 2; // MORTAL=2, ARCH=3, CELESTIAL=4
    int16_t skillId = 0;
    bool skillLearned = false;
    int currentMp = 0;
    uint64_t cooldownReadyAtMs = 0;
};

struct CastResult {
    bool ok = false;
    CastError error = CastError::None;
    int damageMultiplierPercent = 100;
    int mpConsumed = 0;
    uint64_t nextReadyMs = 0;
};

class SkillCooldownTable {
public:
    void SetCooldown(int16_t skillId, uint64_t readyAtMs);
    uint64_t ReadyAtMs(int16_t skillId) const noexcept;
    bool IsOnCooldown(int16_t skillId, uint64_t nowMs) const noexcept;

private:
    std::unordered_map<int16_t, uint64_t> readyAt_;
};

uint32_t TranscendenceSkillBitMask(int16_t skillId) noexcept;
uint64_t MonotonicNowMs() noexcept;
const TranscendenceSkillDef* FindTranscendenceSkill(int16_t skillId) noexcept;
int16_t TranscendenceSkillForBookItem(int16_t itemIndex) noexcept;
int16_t BookItemForTranscendenceSkill(int16_t skillId) noexcept;
UnlockError UnlockTranscendenceSkill(uint32_t& secLearnedSkill,
                                     CharacterClass cls,
                                     int classMaster,
                                     int16_t skillId) noexcept;
CastResult CanCastTranscendence(const TranscendenceCastContext& ctx, uint64_t nowMs) noexcept;
TranscendenceCombatEffect EvaluateTranscendenceCombatEffect(int16_t skillId,
                                                            int32_t baseDamage,
                                                            int32_t targetCount) noexcept;

} // namespace wydm
