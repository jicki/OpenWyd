#include "WydM/ClassSystem.h"

#include "Basedef.h"
#include "WydM/WydMConfig.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace wydm {

namespace {

constexpr int kHpIncrementByClass[kMaxSupportedClasses] = {3, 1, 1, 2, 4};
constexpr int kMpIncrementByClass[kMaxSupportedClasses] = {1, 3, 2, 1, 1};

} // namespace

bool IsValidClass(int cls) noexcept {
    return cls >= 0 && cls < kMaxSupportedClasses;
}

uint32_t ClassEquipMask(int cls) noexcept {
    if (!IsValidClass(cls)) {
        return 0u;
    }
    return 1u << static_cast<uint32_t>(cls);
}

bool CanClassEquip(int cls, uint32_t efClassMask) noexcept {
    if (!IsValidClass(cls)) {
        return false;
    }
    if (efClassMask == 0u) {
        return true;
    }
    return (efClassMask & ClassEquipMask(cls)) != 0u;
}

int HpIncrementPerLevel(int cls) noexcept {
    if (!IsValidClass(cls)) {
        return 0;
    }
    return kHpIncrementByClass[cls];
}

int MpIncrementPerLevel(int cls) noexcept {
    if (!IsValidClass(cls)) {
        return 0;
    }
    return kMpIncrementByClass[cls];
}

int ComputeWarriorMeleeDamage(const WarriorDamageInput& input) noexcept {
    const int64_t str = std::max<int64_t>(0, input.strength);
    const int64_t weapon = std::max<int64_t>(0, input.weaponDamage);
    const int64_t mastery = std::max<int64_t>(0, input.mastery);
    const int64_t mult = std::clamp<int64_t>(input.skillMultiplierPercent, 1, 1000);

    // Base physical scaling: Warrior focuses on high STR + weapon + mastery synergy.
    const int64_t strTerm = (str * 3) / 4;
    const int64_t masteryTerm = (mastery * 5) / 4;
    const int64_t baseDamage = std::max<int64_t>(1, 10 + strTerm + weapon + masteryTerm);

    // Multiply with saturation guard to avoid signed integer overflow under UBSan.
    const int64_t maxBeforeMult = static_cast<int64_t>(kMaxWarriorMeleeDamage) * 100;
    if (baseDamage >= maxBeforeMult / mult) {
        return kMaxWarriorMeleeDamage;
    }
    const int64_t scaled = std::max<int64_t>(1, (baseDamage * mult) / 100);
    return static_cast<int>(std::min<int64_t>(scaled, kMaxWarriorMeleeDamage));
}

STRUCT_MOB BuildWarriorFallbackBaseMob(const STRUCT_MOB& tkTemplate) noexcept {
    STRUCT_MOB wr = tkTemplate;
    std::memset(wr.MobName, 0, sizeof(wr.MobName));
    wr.MobName[0] = 'W';
    wr.MobName[1] = 'R';
    wr.Class = static_cast<char>(CharacterClass::WR);

    wr.BaseScore.Level = 0;
    wr.BaseScore.Ac = 6;
    wr.BaseScore.Damage = 7;
    wr.BaseScore.AttackRun = 82;
    wr.BaseScore.MaxHp = 95;
    wr.BaseScore.MaxMp = 35;
    wr.BaseScore.Hp = 95;
    wr.BaseScore.Mp = 35;
    wr.BaseScore.Str = 10;
    wr.BaseScore.Int = 3;
    wr.BaseScore.Dex = 6;
    wr.BaseScore.Con = 8;
    wr.CurrentScore = wr.BaseScore;
    return wr;
}

} // namespace wydm
