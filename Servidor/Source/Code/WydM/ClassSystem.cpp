#include "WydM/ClassSystem.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/WydMConfig.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace wydm {

namespace {

constexpr int kHpIncrementByClass[kMaxSupportedClasses] = {3, 1, 1, 2, 4};
constexpr int kMpIncrementByClass[kMaxSupportedClasses] = {1, 3, 2, 1, 1};
constexpr const char* kClassCodeNames[kMaxSupportedClasses] = {"TK", "FM", "BM", "HT", "WR"};

} // namespace

bool IsValidClass(int cls) noexcept {
    return cls >= 0 && cls < kMaxSupportedClasses;
}

const char* ClassCodeName(int cls) noexcept {
    if (!IsValidClass(cls)) {
        return "UNKNOWN";
    }
    return kClassCodeNames[cls];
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

int ResolveEquipCheckClass(int mobClass, int classMaster, int mortalFace) noexcept {
    // Warrior shares TK placeholder face (sIndex=1) until dedicated mesh assets ship,
    // so Arch/Celestial Warriors must keep class WR (4) rather than deriving MortalFace/10.
    if (mobClass == static_cast<int>(CharacterClass::WR)) {
        return mobClass;
    }
    if (classMaster != MORTAL) {
        return mortalFace / 10;
    }
    return mobClass;
}

int ClassBaseSkillStart(int cls) noexcept {
    if (!IsValidClass(cls)) {
        return -1;
    }
    if (cls == static_cast<int>(CharacterClass::WR)) {
        return kWarriorBaseSkillStart;
    }
    return cls * MAX_SKILL;
}

bool IsClassBaseSkill(int cls, int skillId) noexcept {
    const int start = ClassBaseSkillStart(cls);
    if (start < 0) {
        return false;
    }
    return skillId >= start && skillId < start + MAX_SKILL;
}

bool IsAnyClassBaseSkill(int skillId) noexcept {
    return (skillId >= 0 && skillId < 96) ||
           (skillId >= kWarriorBaseSkillStart &&
            skillId < kWarriorBaseSkillStart + kWarriorBaseSkillCount);
}

bool CanClassCastSkill(int mobClass, int skillId) noexcept {
    if (!IsValidClass(mobClass)) {
        return false;
    }
    if (IsAnyClassBaseSkill(skillId)) {
        return IsClassBaseSkill(mobClass, skillId);
    }
    return true;
}

int DecodeLearnSkillDetailToSkillIndex(int detail) noexcept {
    if (detail >= kWarriorSkillItemStart && detail < kWarriorSkillItemStart + kWarriorSkillItemCount) {
        return kWarriorBaseSkillStart + (detail - kWarriorSkillItemStart);
    }
    const int offset = detail - 5000;
    if (IsAnyClassBaseSkill(offset)) {
        return offset;
    }
    return -1;
}

int ResolveLearnSkillIndex(int mobClass, int detail) noexcept {
    const int skillIndex = DecodeLearnSkillDetailToSkillIndex(detail);
    if (!IsClassBaseSkill(mobClass, skillIndex)) {
        return -1;
    }
    return skillIndex;
}

bool PopulateWarriorSkillShopList(int mobClass, STRUCT_ITEM* list, int listCount) noexcept {
    if (mobClass != static_cast<int>(CharacterClass::WR) || list == nullptr || listCount < 27) {
        return false;
    }
    std::memset(list, 0, sizeof(STRUCT_ITEM) * static_cast<size_t>(listCount));
    for (int line = 0; line < 3; ++line) {
        for (int col = 0; col < 8; ++col) {
            const int slot = line * 9 + col;
            list[slot].sIndex = static_cast<short>(kWarriorSkillItemStart + line * 8 + col);
        }
    }
    return true;
}

bool CanEquipItemEntry(const STRUCT_ITEMLIST& itemDef,
                       const STRUCT_SCORE& score,
                       int pos,
                       int mobClass,
                       int classMaster,
                       int mortalFace,
                       int itemIndex) noexcept {
    if (pos == 15) {
        return false;
    }
    if (pos != -1) {
        if (pos < 0 || pos >= 16) {
            return false;
        }
        if (((itemDef.nPos >> pos) & 1) == 0) {
            return false;
        }
    }

    auto findEffect = [&itemDef](short effectCode) noexcept -> int {
        int sum = 0;
        for (int i = 0; i < MAX_STATICEFFECT; ++i) {
            if (itemDef.stEffect[i].sEffect == effectCode) {
                sum += itemDef.stEffect[i].sValue;
            }
        }
        return sum;
    };

    const int resolvedClass = ResolveEquipCheckClass(mobClass, classMaster, mortalFace);
    if (!IsValidClass(resolvedClass)) {
        return false;
    }

    const uint32_t efClassMask = static_cast<uint32_t>(std::max(0, findEffect(EF_CLASS)));
    const bool classAllowed = (efClassMask & ClassEquipMask(resolvedClass)) != 0u;
    if (!classAllowed && classMaster == MORTAL) {
        return false;
    }
    if (!classAllowed && classMaster != MORTAL && pos != 6 && pos != 7) {
        return false;
    }

    const int mobType = findEffect(EF_MOBTYPE);
    if (mobType == ARCH && classMaster == MORTAL) {
        return false;
    }
    if (mobType == MORTAL && classMaster != MORTAL) {
        return false;
    }
    if (mobType == CELESTIAL && (classMaster == MORTAL || classMaster == ARCH)) {
        return false;
    }

    // Matches BASE_CanEquip: non-Mortal characters may only equip Cythera helms (747, 3500..3507) in Pos 1.
    if (classMaster != MORTAL && pos == 1 && itemIndex != 747 && (itemIndex < 3500 || itemIndex > 3507)) {
        return false;
    }

    const int reqLvl = (classMaster == MORTAL) ? itemDef.ReqLvl : 0;
    const int reqStr = (classMaster == MORTAL) ? itemDef.ReqStr : 0;
    const int reqInt = (classMaster == MORTAL) ? itemDef.ReqInt : 0;
    const int reqDex = (classMaster == MORTAL) ? itemDef.ReqDex : 0;
    const int reqCon = (classMaster == MORTAL) ? itemDef.ReqCon : 0;

    if (reqLvl > score.Level) return false;
    if (reqStr > score.Str) return false;
    if (reqInt > score.Int) return false;
    if (reqDex > score.Dex) return false;
    if (reqCon > score.Con) return false;

    return true;
}

std::vector<int> ResolveLevelItemTargetClasses(int rawCls) {
    // Legacy LevelItem.txt uses rawCls == 4 as "all classes" wildcard, 0..3 for TK..HT,
    // and 5 for Warrior-specific rewards.
    if (rawCls == 4) {
        return {0, 1, 2, 3, 4};
    }
    if (rawCls >= 0 && rawCls <= 3) {
        return {rawCls};
    }
    if (rawCls == 5) {
        return {static_cast<int>(CharacterClass::WR)};
    }
    return {};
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

    const int64_t strTerm = (str * 3) / 4;
    const int64_t masteryTerm = (mastery * 5) / 4;
    const int64_t baseDamage = std::max<int64_t>(1, 10 + strTerm + weapon + masteryTerm);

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
    wr.Equip[0].sIndex = kWarriorFaceItemIndex;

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

bool RestoreMobExtraFromExt2Trailer(const STRUCT_EXT2& ext2, int fallbackFaceIndex, STRUCT_MOBExtra& outExtra) noexcept {
    const bool hasMagic =
        ext2.Dummy[118] == 'W' &&
        ext2.Dummy[119] == 'Y' &&
        ext2.Dummy[120] == 'D' &&
        ext2.Dummy[121] == 'E';

    if (!hasMagic) {
        outExtra.ClassMaster = static_cast<short>(MORTAL);
        if (outExtra.MortalFace == 0) {
            outExtra.MortalFace = static_cast<short>(fallbackFaceIndex);
        }
        return false;
    }

    const int rawClassMaster = static_cast<unsigned char>(ext2.Dummy[122]);
    outExtra.ClassMaster = (rawClassMaster >= 1 && rawClassMaster <= 5)
        ? static_cast<short>(rawClassMaster)
        : static_cast<short>(MORTAL);
    outExtra.Citizen = ext2.Dummy[123];
    const int rawFace = static_cast<unsigned char>(ext2.Dummy[124]);
    outExtra.MortalFace = static_cast<short>(rawFace != 0 ? rawFace : fallbackFaceIndex);
    return true;
}

} // namespace wydm
