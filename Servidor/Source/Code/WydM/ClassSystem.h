#pragma once

#include <cstdint>
#include <vector>

struct STRUCT_MOB;
struct STRUCT_MOBExtra;
struct STRUCT_EXT2;
struct STRUCT_ITEM;
struct STRUCT_ITEMLIST;
struct STRUCT_SCORE;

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
// Slots 96..102 are occupied by 7.69 Sephira skills; Warrior base skills occupy
// 24-aligned unused slots 120..143 (120 % 24 == 0, strictly below MAX_SKILLINDEX=248).
constexpr int kWarriorBaseSkillStart = 120;
constexpr int kWarriorBaseSkillCount = 24;
constexpr int kWarriorSkillItemStart = 5460;
constexpr int kWarriorSkillItemCount = 24;
constexpr int kWarriorFaceItemIndex = 45;

bool IsValidClass(int cls) noexcept;
const char* ClassCodeName(int cls) noexcept;
uint32_t ClassEquipMask(int cls) noexcept;
bool CanClassEquip(int cls, uint32_t efClassMask) noexcept;
int ResolveEquipCheckClass(int mobClass, int classMaster, int mortalFace) noexcept;
int ClassBaseSkillStart(int cls) noexcept;
bool IsClassBaseSkill(int cls, int skillId) noexcept;
bool IsAnyClassBaseSkill(int skillId) noexcept;
bool CanClassCastSkill(int mobClass, int skillId) noexcept;
int DecodeLearnSkillDetailToSkillIndex(int detail) noexcept;
int ResolveLearnSkillIndex(int mobClass, int detail) noexcept;
bool PopulateWarriorSkillShopList(int mobClass, STRUCT_ITEM* list, int listCount) noexcept;
bool CanEquipItemEntry(const STRUCT_ITEMLIST& itemDef,
                       const STRUCT_SCORE& score,
                       int pos,
                       int mobClass,
                       int classMaster,
                       int mortalFace,
                       int itemIndex = 0) noexcept;
std::vector<int> ResolveLevelItemTargetClasses(int rawCls);
int HpIncrementPerLevel(int cls) noexcept;
int MpIncrementPerLevel(int cls) noexcept;
int ComputeWarriorMeleeDamage(const WarriorDamageInput& input) noexcept;
STRUCT_MOB BuildWarriorFallbackBaseMob(const STRUCT_MOB& tkTemplate) noexcept;
bool RestoreMobExtraFromExt2Trailer(const STRUCT_EXT2& ext2, int fallbackFaceIndex, STRUCT_MOBExtra& outExtra) noexcept;

} // namespace wydm
