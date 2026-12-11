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

struct TranscendenceSkillDef {
    int16_t skillId = 0;
    CharacterClass ownerClass = CharacterClass::TK;
    int requiredClassMaster = 3; // ARCH=3, CELESTIAL=4
    int mpCost = 0;
    uint64_t cooldownMs = 0;
    int damageMultiplierPercent = 100;
    const char* name = "";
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
CastResult CanCastTranscendence(const TranscendenceCastContext& ctx, uint64_t nowMs) noexcept;

} // namespace wydm
