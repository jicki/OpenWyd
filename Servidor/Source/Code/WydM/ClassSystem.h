#pragma once

#include <cstdint>
#include <vector>

struct STRUCT_MOB;

namespace wydm {

enum class CharacterClass : uint8_t {
    TK = 0,
    FM = 1,
    BM = 2,
    HT = 3,
    WR = 4,
};

struct WarriorDamageInput {
    int strength = 0;
    int weaponDamage = 0;
    int mastery = 0;
    int skillMultiplierPercent = 100;
};

constexpr int kMaxWarriorMeleeDamage = 1000000;

bool IsValidClass(int cls) noexcept;
const char* ClassCodeName(int cls) noexcept;
uint32_t ClassEquipMask(int cls) noexcept;
bool CanClassEquip(int cls, uint32_t efClassMask) noexcept;
int ResolveEquipCheckClass(int mobClass, int classMaster, int mortalFace) noexcept;
std::vector<int> ResolveLevelItemTargetClasses(int rawCls);
int HpIncrementPerLevel(int cls) noexcept;
int MpIncrementPerLevel(int cls) noexcept;
int ComputeWarriorMeleeDamage(const WarriorDamageInput& input) noexcept;
STRUCT_MOB BuildWarriorFallbackBaseMob(const STRUCT_MOB& tkTemplate) noexcept;

} // namespace wydm
