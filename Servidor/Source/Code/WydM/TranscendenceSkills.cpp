#include "WydM/TranscendenceSkills.h"

#include <algorithm>
#include <chrono>
#include <limits>

namespace wydm {

namespace {

constexpr int32_t kWydAffectTickMs = 8000; // AFFECT_1H=450 ticks per 3600s => 8s/tick

constexpr TranscendenceSkillDef kTranscendenceCatalog[] = {
    {
        kSkillTkDivineAegis,
        CharacterClass::TK,
        3,
        120,
        12000,
        185,
        "DivineAegis",
        kBookTkDivineAegis,
        TranscendenceEffectKind::SingleBurst,
        25,    // +25% single-target execution burst
        0,     // single-target only
        1,     // maxTargets
        0,     // secondaryDamagePercent
        0,     // affectType
        0,     // affectValue
        0,     // affectLevel
        0,     // durationMs
        false, // applyToSelf
        false, // applyToParty
        false, // applyToTargets
        0,     // partyRadius
    },
    {
        kSkillFmAstralNova,
        CharacterClass::FM,
        3,
        150,
        14000,
        210,
        "AstralNova",
        kBookFmAstralNova,
        TranscendenceEffectKind::AoeBurst,
        0,     // singleBurstBonusPercent
        5,     // 5-tile AoE radius
        6,     // up to 6 targets (primary + 5 splash)
        75,    // 75% splash damage on secondary targets
        0,     // affectType
        0,     // affectValue
        0,     // affectLevel
        0,     // durationMs
        false, // applyToSelf
        false, // applyToParty
        false, // applyToTargets
        0,     // partyRadius
    },
    {
        kSkillBmPrimalWrath,
        CharacterClass::BM,
        3,
        130,
        13000,
        195,
        "PrimalWrath",
        kBookBmPrimalWrath,
        TranscendenceEffectKind::TeamShield,
        0,     // singleBurstBonusPercent
        3,     // 3-tile cleave radius
        3,     // up to 3 targets
        50,    // 50% cleave splash
        11,    // WYD Escudo Magico (AC += Level/5 + Value)
        120,   // affectValue
        300,   // affectLevel (total +180 AC)
        16000, // 16s duration (2 ticks)
        true,  // applyToSelf
        true,  // applyToParty
        false, // applyToTargets
        8,     // partyRadius
    },
    {
        kSkillHtPhantomVolley,
        CharacterClass::HT,
        3,
        110,
        10000,
        190,
        "PhantomVolley",
        kBookHtPhantomVolley,
        TranscendenceEffectKind::HasteBuff,
        0,     // singleBurstBonusPercent
        0,     // single-target precision shot
        1,     // maxTargets
        0,     // secondaryDamagePercent
        2,     // WYD Velocidade (Run += Value, RSV_HASTE)
        2,     // +2 run speed
        200,   // affectLevel
        16000, // 16s duration (2 ticks)
        true,  // applyToSelf
        false, // applyToParty
        false, // applyToTargets
        0,     // partyRadius
    },
    {
        kSkillWrTitanCleave,
        CharacterClass::WR,
        3,
        100,
        11000,
        205,
        "TitanCleave",
        kBookWrTitanCleave,
        TranscendenceEffectKind::ArmorBreak,
        0,     // singleBurstBonusPercent
        3,     // 3-tile warlord cleave
        4,     // up to 4 targets
        65,    // 65% cleave splash
        12,    // WYD AC% reduction (Ac *= (100 - Value) / 100)
        30,    // 30% armor shred
        250,   // affectLevel
        16000, // 16s duration (2 ticks)
        false, // applyToSelf
        false, // applyToParty
        true,  // applyToTargets
        0,     // partyRadius
    },
};

int32_t ClampDamage64(int64_t val) noexcept {
    if (val <= 0) {
        return 0;
    }
    constexpr int64_t kMaxInt32 = static_cast<int64_t>(std::numeric_limits<int32_t>::max());
    return static_cast<int32_t>(std::min<int64_t>(val, kMaxInt32));
}

} // namespace

void SkillCooldownTable::SetCooldown(int16_t skillId, uint64_t readyAtMs) {
    auto it = readyAt_.find(skillId);
    if (it == readyAt_.end() || readyAtMs > it->second) {
        readyAt_[skillId] = readyAtMs;
    }
}

uint64_t SkillCooldownTable::ReadyAtMs(int16_t skillId) const noexcept {
    auto it = readyAt_.find(skillId);
    return it == readyAt_.end() ? 0u : it->second;
}

bool SkillCooldownTable::IsOnCooldown(int16_t skillId, uint64_t nowMs) const noexcept {
    return nowMs < ReadyAtMs(skillId);
}

uint32_t TranscendenceSkillBitMask(int16_t skillId) noexcept {
    if (skillId < 300 || skillId >= 308) {
        return 0u;
    }
    return uint32_t{1} << (kTranscendenceSkillBitOffset + static_cast<uint32_t>(skillId - 300));
}

uint64_t MonotonicNowMs() noexcept {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

const TranscendenceSkillDef* FindTranscendenceSkill(int16_t skillId) noexcept {
    for (const auto& def : kTranscendenceCatalog) {
        if (def.skillId == skillId) {
            return &def;
        }
    }
    return nullptr;
}

int16_t TranscendenceSkillForBookItem(int16_t itemIndex) noexcept {
    for (const auto& def : kTranscendenceCatalog) {
        if (def.bookItemId != 0 && def.bookItemId == itemIndex) {
            return def.skillId;
        }
    }
    return -1;
}

int16_t BookItemForTranscendenceSkill(int16_t skillId) noexcept {
    const TranscendenceSkillDef* def = FindTranscendenceSkill(skillId);
    return def != nullptr ? def->bookItemId : static_cast<int16_t>(0);
}

UnlockError UnlockTranscendenceSkill(uint32_t& secLearnedSkill,
                                     CharacterClass cls,
                                     int classMaster,
                                     int16_t skillId) noexcept {
    const TranscendenceSkillDef* def = FindTranscendenceSkill(skillId);
    if (def == nullptr) {
        return UnlockError::UnknownSkill;
    }
    if (def->ownerClass != cls) {
        return UnlockError::ClassMismatch;
    }
    if (classMaster < def->requiredClassMaster) {
        return UnlockError::ClassMasterTooLow;
    }
    const uint32_t mask = TranscendenceSkillBitMask(skillId);
    if (mask == 0u) {
        return UnlockError::UnknownSkill;
    }
    if ((secLearnedSkill & mask) != 0u) {
        return UnlockError::AlreadyLearned;
    }
    secLearnedSkill |= mask;
    return UnlockError::Ok;
}

CastResult CanCastTranscendence(const TranscendenceCastContext& ctx, uint64_t nowMs) noexcept {
    CastResult res{};
    const TranscendenceSkillDef* def = FindTranscendenceSkill(ctx.skillId);
    if (def == nullptr) {
        res.error = CastError::UnknownSkill;
        return res;
    }
    if (def->ownerClass != ctx.characterClass) {
        res.error = CastError::ClassMismatch;
        return res;
    }
    if (ctx.classMaster < def->requiredClassMaster) {
        res.error = CastError::ClassMasterTooLow;
        return res;
    }
    if (!ctx.skillLearned) {
        res.error = CastError::NotLearned;
        return res;
    }
    if (ctx.currentMp < def->mpCost) {
        res.error = CastError::InsufficientMp;
        return res;
    }
    if (nowMs < ctx.cooldownReadyAtMs) {
        res.error = CastError::OnCooldown;
        res.nextReadyMs = ctx.cooldownReadyAtMs;
        return res;
    }

    res.ok = true;
    res.error = CastError::None;
    res.damageMultiplierPercent = def->damageMultiplierPercent;
    res.mpConsumed = def->mpCost;
    res.nextReadyMs = nowMs + def->cooldownMs;
    return res;
}

TranscendenceCombatEffect EvaluateTranscendenceCombatEffect(int16_t skillId,
                                                            int32_t baseDamage,
                                                            int32_t targetCount) noexcept {
    TranscendenceCombatEffect out{};
    const TranscendenceSkillDef* def = FindTranscendenceSkill(skillId);
    if (def == nullptr) {
        return out;
    }

    const int32_t maxTargets = std::max<int32_t>(1, def->maxTargets);
    const int32_t effectiveTargets = std::clamp<int32_t>(targetCount, 1, maxTargets);

    const int64_t safeBase = baseDamage > 0 ? static_cast<int64_t>(baseDamage) : 0;
    int64_t primary64 = (safeBase * static_cast<int64_t>(def->damageMultiplierPercent)) / 100;
    if (def->singleBurstBonusPercent > 0) {
        primary64 = (primary64 * static_cast<int64_t>(100 + def->singleBurstBonusPercent)) / 100;
    }

    const int64_t secondary64 =
        (maxTargets > 1 && def->secondaryDamagePercent > 0)
            ? (primary64 * static_cast<int64_t>(def->secondaryDamagePercent)) / 100
            : 0;

    const int32_t primaryDamage = ClampDamage64(primary64);
    const int32_t secondaryDamage = ClampDamage64(secondary64);
    const int64_t total64 = static_cast<int64_t>(primaryDamage) +
                            static_cast<int64_t>(effectiveTargets - 1) * static_cast<int64_t>(secondaryDamage);

    out.valid = true;
    out.skillId = def->skillId;
    out.kind = def->effectKind;
    out.radius = def->radius;
    out.maxTargets = maxTargets;
    out.effectiveTargets = effectiveTargets;
    out.primaryDamage = primaryDamage;
    out.secondaryDamage = secondaryDamage;
    out.secondaryDamagePercent = def->secondaryDamagePercent;
    out.totalDamage = ClampDamage64(total64);
    out.affectType = def->affectType;
    out.affectValue = def->affectValue;
    out.affectLevel = def->affectLevel;
    out.durationMs = def->durationMs;
    out.durationTicks = (def->durationMs > 0)
                            ? ((def->durationMs + kWydAffectTickMs - 1) / kWydAffectTickMs)
                            : 0;
    out.applyToSelf = def->applyToSelf;
    out.applyToParty = def->applyToParty;
    out.applyToTargets = def->applyToTargets;
    out.partyRadius = def->partyRadius;
    if (def->effectKind == TranscendenceEffectKind::ArmorBreak) {
        out.armorBreakPercent = def->affectValue;
    } else if (def->effectKind == TranscendenceEffectKind::TeamShield) {
        out.shieldAcBonus = (def->affectLevel / 5) + def->affectValue;
    } else if (def->effectKind == TranscendenceEffectKind::HasteBuff) {
        out.hasteRunBonus = def->affectValue;
    }
    return out;
}

} // namespace wydm
