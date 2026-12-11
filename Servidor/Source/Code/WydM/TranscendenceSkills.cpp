#include "WydM/TranscendenceSkills.h"

#include <chrono>

namespace wydm {

namespace {

constexpr TranscendenceSkillDef kTranscendenceCatalog[] = {
    {kSkillTkDivineAegis,   CharacterClass::TK, 3, 120, 12000, 185, "DivineAegis"},
    {kSkillFmAstralNova,    CharacterClass::FM, 3, 150, 14000, 210, "AstralNova"},
    {kSkillBmPrimalWrath,   CharacterClass::BM, 3, 130, 13000, 195, "PrimalWrath"},
    {kSkillHtPhantomVolley, CharacterClass::HT, 3, 110, 10000, 190, "PhantomVolley"},
    {kSkillWrTitanCleave,   CharacterClass::WR, 3, 100, 11000, 205, "TitanCleave"},
};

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

} // namespace wydm
