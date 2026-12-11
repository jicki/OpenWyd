#include "test_runner.h"

#include "Basedef.h"
#include "WydM/ClassSystem.h"

#include <limits>

TEST_CASE(warrior_class_validation_and_enum_values) {
    EXPECT_EQ(static_cast<uint8_t>(wydm::CharacterClass::TK), static_cast<uint8_t>(0));
    EXPECT_EQ(static_cast<uint8_t>(wydm::CharacterClass::FM), static_cast<uint8_t>(1));
    EXPECT_EQ(static_cast<uint8_t>(wydm::CharacterClass::BM), static_cast<uint8_t>(2));
    EXPECT_EQ(static_cast<uint8_t>(wydm::CharacterClass::HT), static_cast<uint8_t>(3));
    EXPECT_EQ(static_cast<uint8_t>(wydm::CharacterClass::WR), static_cast<uint8_t>(4));

    for (int cls = 0; cls < 5; ++cls) {
        EXPECT_TRUE(wydm::IsValidClass(cls));
    }
    EXPECT_FALSE(wydm::IsValidClass(-1));
    EXPECT_FALSE(wydm::IsValidClass(5));
    EXPECT_FALSE(wydm::IsValidClass(99));
}

TEST_CASE(warrior_hp_mp_increments_match_legacy_and_add_wr) {
    const int expectedHp[5] = {3, 1, 1, 2, 4};
    const int expectedMp[5] = {1, 3, 2, 1, 1};
    for (int cls = 0; cls < 5; ++cls) {
        EXPECT_EQ(wydm::HpIncrementPerLevel(cls), expectedHp[cls]);
        EXPECT_EQ(wydm::MpIncrementPerLevel(cls), expectedMp[cls]);
    }
    EXPECT_EQ(wydm::HpIncrementPerLevel(-1), 0);
    EXPECT_EQ(wydm::HpIncrementPerLevel(5), 0);
    EXPECT_EQ(wydm::MpIncrementPerLevel(-1), 0);
    EXPECT_EQ(wydm::MpIncrementPerLevel(5), 0);
}

TEST_CASE(warrior_equip_mask_and_class_restrictions) {
    EXPECT_EQ(wydm::ClassEquipMask(0), static_cast<uint32_t>(0x01));
    EXPECT_EQ(wydm::ClassEquipMask(1), static_cast<uint32_t>(0x02));
    EXPECT_EQ(wydm::ClassEquipMask(2), static_cast<uint32_t>(0x04));
    EXPECT_EQ(wydm::ClassEquipMask(3), static_cast<uint32_t>(0x08));
    EXPECT_EQ(wydm::ClassEquipMask(4), static_cast<uint32_t>(0x10));
    EXPECT_EQ(wydm::ClassEquipMask(5), static_cast<uint32_t>(0));

    EXPECT_TRUE(wydm::CanClassEquip(4, 0x10));
    EXPECT_TRUE(wydm::CanClassEquip(4, 0x11));
    EXPECT_FALSE(wydm::CanClassEquip(4, 0x01));
    EXPECT_FALSE(wydm::CanClassEquip(4, 0x0F));
    EXPECT_TRUE(wydm::CanClassEquip(4, 0));
    EXPECT_FALSE(wydm::CanClassEquip(-1, 0));
    EXPECT_FALSE(wydm::CanClassEquip(5, 0));
}

TEST_CASE(warrior_melee_damage_monotonic_and_overflow_safe) {
    wydm::WarriorDamageInput base{100, 50, 20, 100};
    wydm::WarriorDamageInput higherStr{200, 50, 20, 100};
    wydm::WarriorDamageInput higherWeapon{100, 120, 20, 100};
    wydm::WarriorDamageInput higherMastery{100, 50, 80, 100};

    int dBase = wydm::ComputeWarriorMeleeDamage(base);
    int dStr = wydm::ComputeWarriorMeleeDamage(higherStr);
    int dWeapon = wydm::ComputeWarriorMeleeDamage(higherWeapon);
    int dMastery = wydm::ComputeWarriorMeleeDamage(higherMastery);

    EXPECT_GT(dBase, 0);
    EXPECT_GT(dStr, dBase);
    EXPECT_GT(dWeapon, dBase);
    EXPECT_GT(dMastery, dBase);

    wydm::WarriorDamageInput huge{
        std::numeric_limits<int>::max() / 2,
        std::numeric_limits<int>::max() / 2,
        std::numeric_limits<int>::max() / 2,
        1000
    };
    int dHuge = wydm::ComputeWarriorMeleeDamage(huge);
    EXPECT_GT(dHuge, 0);
    EXPECT_LE(dHuge, wydm::kMaxWarriorMeleeDamage);

    wydm::WarriorDamageInput negative{-50, -10, -5, -1};
    EXPECT_GE(wydm::ComputeWarriorMeleeDamage(negative), 1);
}

TEST_CASE(warrior_base_mob_fallback_and_level_lifecycle) {
    STRUCT_MOB tkTemplate{};
    tkTemplate.Class = 0;
    tkTemplate.SPX = 2096;
    tkTemplate.SPY = 2096;
    tkTemplate.Equip[0].sIndex = 1;
    tkTemplate.Equip[6].sIndex = 861;

    STRUCT_MOB wr = wydm::BuildWarriorFallbackBaseMob(tkTemplate);
    EXPECT_EQ(static_cast<int>(wr.Class), 4);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.Str), 10);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.Int), 3);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.Dex), 6);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.Con), 8);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.MaxHp), 95);
    EXPECT_EQ(static_cast<int>(wr.BaseScore.MaxMp), 35);
    EXPECT_EQ(static_cast<int>(wr.CurrentScore.MaxHp), 95);
    EXPECT_EQ(wr.SPX, 2096);
    EXPECT_EQ(wr.SPY, 2096);

    int hp = wr.BaseScore.MaxHp;
    int mp = wr.BaseScore.MaxMp;
    for (int lvl = 1; lvl <= 399; ++lvl) {
        hp += wydm::HpIncrementPerLevel(wr.Class);
        mp += wydm::MpIncrementPerLevel(wr.Class);
    }
    EXPECT_EQ(hp, 95 + 399 * 4);
    EXPECT_EQ(mp, 35 + 399 * 1);
}
