#include "test_runner.h"

#include "Basedef.h"
#include "ItemEffect.h"
#include "WydM/ClassSystem.h"
#include "WydM/SkillPresets.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string RepoPath(const char* relPath) {
#ifdef OPENWYD_REPO_ROOT
    return std::string(OPENWYD_REPO_ROOT) + "/" + relPath;
#else
    return std::string(relPath);
#endif
}

bool ReadXor5aFile(const std::string& path, size_t expectedSize, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    ifs.seekg(0, std::ios::end);
    const std::streamoff sz = ifs.tellg();
    if (sz < 0 || static_cast<size_t>(sz) != expectedSize) {
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize(expectedSize);
    if (!ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        return false;
    }
    // XOR payload bytes (all bytes except 4-byte trailing checksum)
    for (size_t i = 0; i + 4 < expectedSize; ++i) {
        out[i] ^= 0x5Au;
    }
    return true;
}

struct ClientItemListRecord {
    char Name[64];
    int16_t nIndexMesh;
    int16_t nIndexTexture;
    int16_t nIndexVisualEffect;
    int16_t nReqLvl;
    int16_t nReqStr;
    int16_t nReqInt;
    int16_t nReqDex;
    int16_t nReqCon;
    struct {
        int16_t sEffect;
        int16_t sValue;
    } stEffect[12];
    int32_t nPrice;
    int16_t nUnique;
    int16_t UNK_1;
    int32_t nPos;
    int16_t nExtra;
    int16_t nGrade;
    int32_t UNK_2;
    int16_t mType;
    int16_t mData;
    int16_t UNK_3;
    int16_t UNK_4;
    uint16_t UnkNewValues[4];
};
static_assert(sizeof(ClientItemListRecord) == 164, "Client STRUCT_ITEMLIST must remain 164 bytes");

struct ClientSpellRecord {
    int32_t SkillPoint;
    int32_t TargetType;
    int32_t ManaSpent;
    int32_t Delay;
    int32_t Range;
    int32_t InstanceType;
    int32_t InstanceValue;
    int32_t TickType;
    int32_t TickValue;
    int32_t AffectType;
    int32_t AffectValue;
    int32_t AffectTime;
    char Act1[8];
    char Act2[8];
    int32_t InstanceAttribute;
    int32_t TickAttribute;
    int32_t Aggressive;
    int32_t MaxTarget;
    int32_t bParty;
    int32_t AffectResist;
    int32_t Passive;
    int32_t ForceDamage;
    int32_t SkillIndex;
    int32_t Reserved;
};
static_assert(sizeof(ClientSpellRecord) == 104, "Client STRUCT_SPELL must remain 104 bytes");

int FindStaticEffect(const STRUCT_ITEMLIST& def, short effectCode) {
    for (int i = 0; i < MAX_STATICEFFECT; ++i) {
        if (def.stEffect[i].sEffect == effectCode) {
            return def.stEffect[i].sValue;
        }
    }
    return 0;
}

int FindClientStaticEffect(const ClientItemListRecord& def, short effectCode) {
    for (int i = 0; i < 12; ++i) {
        if (def.stEffect[i].sEffect == effectCode) {
            return def.stEffect[i].sValue;
        }
    }
    return 0;
}

} // namespace

TEST_CASE(phase09_struct_sizes_match_binary_spec) {
    EXPECT_EQ(sizeof(STRUCT_ITEMLIST), static_cast<size_t>(140));
    EXPECT_EQ(sizeof(STRUCT_SPELL), static_cast<size_t>(84));
    EXPECT_EQ(MAX_ITEMLIST, 6500);
    EXPECT_EQ(MAX_SKILLINDEX, 248);
}

TEST_CASE(phase09_warrior_skill_slot_mapping_preserves_sephira) {
    EXPECT_EQ(wydm::ClassBaseSkillStart(0), 0);
    EXPECT_EQ(wydm::ClassBaseSkillStart(1), 24);
    EXPECT_EQ(wydm::ClassBaseSkillStart(2), 48);
    EXPECT_EQ(wydm::ClassBaseSkillStart(3), 72);
    EXPECT_EQ(wydm::ClassBaseSkillStart(4), wydm::kWarriorBaseSkillStart);
    EXPECT_EQ(wydm::kWarriorBaseSkillStart, 120);
    EXPECT_EQ(wydm::kWarriorBaseSkillStart % 24, 0);
    EXPECT_EQ(wydm::ClassBaseSkillStart(-1), -1);
    EXPECT_EQ(wydm::ClassBaseSkillStart(5), -1);

    // Sephira skills 96..102 must NOT be classified as class base skills.
    for (int seph = 96; seph <= 102; ++seph) {
        EXPECT_FALSE(wydm::IsAnyClassBaseSkill(seph));
        for (int cls = 0; cls < 5; ++cls) {
            EXPECT_TRUE(wydm::CanClassCastSkill(cls, seph));
        }
    }
    // Warrior base skills 120..143 ARE class base skills and MUST be rejected for TK/FM/BM/HT.
    for (int sid = 120; sid < 144; ++sid) {
        EXPECT_TRUE(wydm::IsAnyClassBaseSkill(sid));
        EXPECT_TRUE(wydm::IsClassBaseSkill(4, sid));
        EXPECT_TRUE(wydm::CanClassCastSkill(4, sid));
        for (int otherCls = 0; otherCls < 4; ++otherCls) {
            EXPECT_FALSE(wydm::IsClassBaseSkill(otherCls, sid));
            EXPECT_FALSE(wydm::CanClassCastSkill(otherCls, sid));
        }
    }
    // Warrior MUST NOT cast TK/FM/BM/HT skills 0..95.
    for (int sid = 0; sid < 96; ++sid) {
        EXPECT_FALSE(wydm::CanClassCastSkill(4, sid));
        EXPECT_TRUE(wydm::CanClassCastSkill(sid / 24, sid));
    }

    // Skill learning (MSG_ApplyBonus BonusType=2):
    // Warrior learns via canonical skill item IDs 5460..5483 (and legacy 5120..5143) -> 120..143.
    for (int bit = 0; bit < 24; ++bit) {
        const int canonicalDetail = wydm::kWarriorSkillItemStart + bit;
        EXPECT_EQ(wydm::DecodeLearnSkillDetailToSkillIndex(canonicalDetail), 120 + bit);
        EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, canonicalDetail), 120 + bit);
        EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5120 + bit), 120 + bit);
        for (int otherCls = 0; otherCls < 4; ++otherCls) {
            EXPECT_EQ(wydm::ResolveLearnSkillIndex(otherCls, canonicalDetail), -1);
            EXPECT_EQ(wydm::ResolveLearnSkillIndex(otherCls, 5120 + bit), -1);
        }
        EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5000 + bit), -1);
        EXPECT_EQ(wydm::ResolveLearnSkillIndex(0, 5000 + bit), bit);
    }
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5096), -1);
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5144), -1);
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5459), -1);
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, 5484), -1);

    auto wrAllBase = wydm::LearnedSkillSet::FromMobBitmasks(0x00FFFFFFu, 0u, 4);
    for (int sid = 120; sid < 144; ++sid) {
        EXPECT_TRUE(wrAllBase.Contains(static_cast<int16_t>(sid)));
    }
    for (int seph = 96; seph <= 102; ++seph) {
        EXPECT_FALSE(wrAllBase.Contains(static_cast<int16_t>(seph)));
    }
}

TEST_CASE(phase09_new_warrior_uses_face_45) {
    STRUCT_MOB tkTemplate{};
    tkTemplate.Class = 0;
    tkTemplate.Equip[0].sIndex = 1;
    STRUCT_MOB wr = wydm::BuildWarriorFallbackBaseMob(tkTemplate);
    EXPECT_EQ(static_cast<int>(wr.Class), 4);
    EXPECT_EQ(static_cast<int>(wr.Equip[0].sIndex), wydm::kWarriorFaceItemIndex);
    EXPECT_EQ(static_cast<int>(wr.Equip[0].sIndex), 45);

    std::ifstream baseMobJson(RepoPath("Servidor/Data/DBSrv/Config/baseMob.json"));
    EXPECT_TRUE(baseMobJson.is_open());
    std::stringstream buf;
    buf << baseMobJson.rdbuf();
    const std::string content = buf.str();
    const size_t wrPos = content.find("\"WR\"");
    EXPECT_NE(wrPos, std::string::npos);
    if (wrPos != std::string::npos) {
        const size_t facePos = content.find("\"Face\": [45,", wrPos);
        EXPECT_NE(facePos, std::string::npos);
    }
}

TEST_CASE(phase09_warrior_itemlist_binary_parity_and_equip_rules) {
    std::vector<uint8_t> srvRaw;
    std::vector<uint8_t> cliRaw;
    EXPECT_TRUE(ReadXor5aFile(RepoPath("Servidor/Data/Common/ItemList.bin"),
                              static_cast<size_t>(MAX_ITEMLIST) * sizeof(STRUCT_ITEMLIST) + 4,
                              srvRaw));
    EXPECT_TRUE(ReadXor5aFile(RepoPath("v769ClientRelease/ItemList.bin"),
                              static_cast<size_t>(MAX_ITEMLIST) * sizeof(ClientItemListRecord) + 4,
                              cliRaw));
    if (srvRaw.empty() || cliRaw.empty()) {
        return;
    }

    const auto readSrv = [&](int id) {
        STRUCT_ITEMLIST item{};
        std::memcpy(&item, srvRaw.data() + static_cast<size_t>(id) * sizeof(STRUCT_ITEMLIST), sizeof(item));
        return item;
    };
    const auto readCli = [&](int id) {
        ClientItemListRecord item{};
        std::memcpy(&item, cliRaw.data() + static_cast<size_t>(id) * sizeof(ClientItemListRecord), sizeof(item));
        return item;
    };

    // Warrior face 45 + starter/mid/endgame weapon & armor IDs
    const std::array<int, 16> warriorItemIds = {
        45,
        6100, 6101, 6102, 6103, 6104,
        6110, 6111, 6112, 6113, 6114,
        6120, 6121, 6122, 6123, 6124,
    };

    for (int id : warriorItemIds) {
        const STRUCT_ITEMLIST sItem = readSrv(id);
        const ClientItemListRecord cItem = readCli(id);

        EXPECT_NE(std::strlen(sItem.Name), static_cast<size_t>(0));
        EXPECT_EQ(std::string(sItem.Name), std::string(cItem.Name));
        EXPECT_EQ(sItem.nPos, static_cast<short>(cItem.nPos));
        EXPECT_EQ(sItem.ReqLvl, cItem.nReqLvl);
        EXPECT_EQ(sItem.nUnique, cItem.nUnique);
        EXPECT_EQ(FindStaticEffect(sItem, EF_CLASS), 0x10);
        EXPECT_EQ(FindClientStaticEffect(cItem, EF_CLASS), 0x10);
    }

    // Verify all 24 Warrior skill-icon ItemList entries (5460..5483) in both 140B server and 164B client BINs
    for (int bit = 0; bit < wydm::kWarriorSkillItemCount; ++bit) {
        const int id = wydm::kWarriorSkillItemStart + bit;
        const STRUCT_ITEMLIST sItem = readSrv(id);
        const ClientItemListRecord cItem = readCli(id);

        EXPECT_NE(std::strlen(sItem.Name), static_cast<size_t>(0));
        EXPECT_EQ(std::string(sItem.Name), std::string(cItem.Name));
        EXPECT_EQ(sItem.IndexMesh, static_cast<short>(-1));
        EXPECT_EQ(cItem.nIndexMesh, static_cast<int16_t>(-1));
        EXPECT_EQ(sItem.IndexTexture, static_cast<short>(wydm::kWarriorBaseSkillStart + bit));
        EXPECT_EQ(cItem.nIndexTexture, static_cast<int16_t>(wydm::kWarriorBaseSkillStart + bit));
        EXPECT_EQ(FindStaticEffect(sItem, EF_CLASS), 0x10);
        EXPECT_EQ(FindClientStaticEffect(cItem, EF_CLASS), 0x10);
    }

    // Equip checks against real loaded server ItemList records
    STRUCT_SCORE highMortal{};
    highMortal.Level = 200;
    highMortal.Str = 600;
    highMortal.Int = 100;
    highMortal.Dex = 300;
    highMortal.Con = 300;

    STRUCT_SCORE lowMortal{};
    lowMortal.Level = 10;
    lowMortal.Str = 20;
    lowMortal.Int = 5;
    lowMortal.Dex = 10;
    lowMortal.Con = 10;

    const STRUCT_ITEMLIST starterSword = readSrv(6100);
    const STRUCT_ITEMLIST universalDagger = readSrv(861);
    const STRUCT_ITEMLIST tkLeatherHelm = readSrv(1101);

    // Verify EVERY generated Warrior equipment item (6100..6104, 6110..6114, 6120..6124) is equippable
    // by its intended Warrior tier and rejected for TK/FM/BM/HT.
    auto slotFromNPos = [](short nPos) -> int {
        for (int p = 0; p < 16; ++p) {
            if (((nPos >> p) & 1) != 0) {
                return p;
            }
        }
        return -1;
    };

    const std::array<int, 5> starterIds = {6100, 6101, 6102, 6103, 6104};
    for (int id : starterIds) {
        const STRUCT_ITEMLIST item = readSrv(id);
        const int pos = slotFromNPos(item.nPos);
        EXPECT_GE(pos, 1);
        EXPECT_TRUE(wydm::CanEquipItemEntry(item, lowMortal, pos, 4, MORTAL, 45, id));
        for (int otherCls = 0; otherCls < 4; ++otherCls) {
            EXPECT_FALSE(wydm::CanEquipItemEntry(item, highMortal, pos, otherCls, MORTAL, otherCls * 10 + 1, id));
        }
    }

    const std::array<int, 5> midIds = {6110, 6111, 6112, 6113, 6114};
    for (int id : midIds) {
        const STRUCT_ITEMLIST item = readSrv(id);
        const int pos = slotFromNPos(item.nPos);
        EXPECT_GE(pos, 1);
        EXPECT_FALSE(wydm::CanEquipItemEntry(item, lowMortal, pos, 4, MORTAL, 45, id));
        EXPECT_TRUE(wydm::CanEquipItemEntry(item, highMortal, pos, 4, MORTAL, 45, id));
        for (int otherCls = 0; otherCls < 4; ++otherCls) {
            EXPECT_FALSE(wydm::CanEquipItemEntry(item, highMortal, pos, otherCls, MORTAL, otherCls * 10 + 1, id));
        }
    }

    const std::array<int, 5> endgameIds = {6120, 6121, 6122, 6123, 6124};
    for (int id : endgameIds) {
        const STRUCT_ITEMLIST item = readSrv(id);
        const int pos = slotFromNPos(item.nPos);
        EXPECT_GE(pos, 2); // Arch/Celestial endgame items must NOT be Pos=1 non-Cythera helms
        EXPECT_FALSE(wydm::CanEquipItemEntry(item, highMortal, pos, 4, MORTAL, 45, id));
        EXPECT_TRUE(wydm::CanEquipItemEntry(item, highMortal, pos, 4, ARCH, 1, id));
        EXPECT_TRUE(wydm::CanEquipItemEntry(item, highMortal, pos, 4, CELESTIAL, 45, id));
        if (pos != 6 && pos != 7) {
            for (int otherCls = 0; otherCls < 4; ++otherCls) {
                EXPECT_FALSE(wydm::CanEquipItemEntry(item, highMortal, pos, otherCls, ARCH, otherCls * 10 + 1, id));
            }
        }
    }

    // Wrong slot rejected; non-Cythera helm at pos=1 rejected for Arch/Celestial (matching real BASE_CanEquip).
    EXPECT_FALSE(wydm::CanEquipItemEntry(starterSword, highMortal, 2, 4, MORTAL, 45, 6100));
    EXPECT_FALSE(wydm::CanEquipItemEntry(readSrv(6111), highMortal, 1, 4, ARCH, 45, 6111));
    EXPECT_FALSE(wydm::CanEquipItemEntry(readSrv(6101), highMortal, 1, 4, CELESTIAL, 45, 6101));

    // Warrior CAN equip universal EF_CLASS=255 dagger, CANNOT equip TK-only EF_CLASS=1 leather helm
    EXPECT_TRUE(wydm::CanEquipItemEntry(universalDagger, lowMortal, 6, 4, MORTAL, 45, 861));
    EXPECT_FALSE(wydm::CanEquipItemEntry(tkLeatherHelm, highMortal, 1, 4, MORTAL, 45, 1101));
}

TEST_CASE(phase09_warrior_24_skills_csv_and_bin_parity) {
    std::vector<uint8_t> cliSkillRaw;
    EXPECT_TRUE(ReadXor5aFile(RepoPath("v769ClientRelease/SkillData.bin"),
                              static_cast<size_t>(MAX_SKILLINDEX) * sizeof(ClientSpellRecord) + 4,
                              cliSkillRaw));
    if (cliSkillRaw.empty()) {
        return;
    }

    // Parse Servidor/Data/Common/skilldata.csv
    std::ifstream csv(RepoPath("Servidor/Data/Common/skilldata.csv"));
    EXPECT_TRUE(csv.is_open());
    if (!csv.is_open()) {
        return;
    }

    struct CsvSkill {
        bool present = false;
        int skillPoint = 0;
        int targetType = 0;
        int manaSpent = 0;
        int delay = 0;
        int range = 0;
        int instanceType = 0;
        int instanceValue = 0;
        int tickType = 0;
        int tickValue = 0;
        int affectType = 0;
        int affectValue = 0;
        int passive = 0;
        std::string name;
    };
    std::array<CsvSkill, MAX_SKILLINDEX> csvSkills{};

    std::string line;
    while (std::getline(csv, line)) {
        if (line.empty()) {
            continue;
        }
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            cols.push_back(tok);
        }
        if (cols.size() < 24) {
            continue;
        }
        int idx = std::stoi(cols[0]);
        if (idx < 0 || idx >= MAX_SKILLINDEX) {
            continue;
        }
        CsvSkill entry{};
        entry.present = true;
        entry.skillPoint = std::stoi(cols[1]);
        entry.targetType = std::stoi(cols[2]);
        entry.manaSpent = std::stoi(cols[3]);
        entry.delay = std::stoi(cols[4]);
        entry.range = std::stoi(cols[5]);
        entry.instanceType = std::stoi(cols[6]);
        entry.instanceValue = std::stoi(cols[7]);
        entry.tickType = std::stoi(cols[8]);
        entry.tickValue = std::stoi(cols[9]);
        entry.affectType = std::stoi(cols[10]);
        entry.affectValue = std::stoi(cols[11]);
        entry.passive = std::stoi(cols[21]);
        entry.name = cols[23];
        csvSkills[static_cast<size_t>(idx)] = entry;
    }

    // 1. Sephira 96..102 must remain intact and NOT overwritten by Warrior skills.
    EXPECT_TRUE(csvSkills[96].present);
    EXPECT_EQ(csvSkills[96].name.find("WR_"), std::string::npos);
    EXPECT_TRUE(csvSkills[102].present);
    EXPECT_EQ(csvSkills[102].name.find("WR_"), std::string::npos);

    // 2. All 24 Warrior skills (120..143) must exist in CSV and client SkillData.bin with valid metadata.
    for (int sid = wydm::kWarriorBaseSkillStart; sid < wydm::kWarriorBaseSkillStart + wydm::kWarriorBaseSkillCount; ++sid) {
        const CsvSkill& c = csvSkills[static_cast<size_t>(sid)];
        EXPECT_TRUE(c.present);
        EXPECT_GT(c.skillPoint, 0);
        EXPECT_GE(c.manaSpent, 0);
        EXPECT_GE(c.delay, 0);
        EXPECT_GE(c.range, 0);
        EXPECT_EQ(c.name.rfind("WR_", 0), static_cast<size_t>(0));

        // Must either deal damage, apply tick/affect buff, or be passive
        const bool hasGameplayEffect = (c.instanceValue > 0) || (c.tickType > 0) || (c.affectType > 0) || (c.passive == 1);
        EXPECT_TRUE(hasGameplayEffect);

        ClientSpellRecord binRec{};
        std::memcpy(&binRec, cliSkillRaw.data() + static_cast<size_t>(sid) * sizeof(ClientSpellRecord), sizeof(binRec));
        EXPECT_EQ(binRec.SkillPoint, c.skillPoint);
        EXPECT_EQ(binRec.TargetType, c.targetType);
        EXPECT_EQ(binRec.ManaSpent, c.manaSpent);
        EXPECT_EQ(binRec.Delay, c.delay);
        EXPECT_EQ(binRec.Range, c.range);
        EXPECT_EQ(binRec.InstanceType, c.instanceType);
        EXPECT_EQ(binRec.InstanceValue, c.instanceValue);
        EXPECT_EQ(binRec.Passive, c.passive);
        EXPECT_EQ(binRec.SkillIndex, sid + 1);
    }
}

TEST_CASE(phase09_warrior_skill_master_shop_population) {
    // Warrior skill learning detail decode + class validation
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, wydm::kWarriorSkillItemStart), 120);
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(4, wydm::kWarriorSkillItemStart + 23), 143);
    EXPECT_EQ(wydm::ResolveLearnSkillIndex(0, wydm::kWarriorSkillItemStart), -1);

    // Warrior skill master shop list populates 3x8 grid slots (0..7, 9..16, 18..25) with 5460..5483
    std::array<STRUCT_ITEM, MAX_SHOPLIST> shopList{};
    EXPECT_FALSE(wydm::PopulateWarriorSkillShopList(0, shopList.data(), MAX_SHOPLIST));
    EXPECT_FALSE(wydm::PopulateWarriorSkillShopList(4, nullptr, MAX_SHOPLIST));
    EXPECT_FALSE(wydm::PopulateWarriorSkillShopList(4, shopList.data(), 26));
    EXPECT_TRUE(wydm::PopulateWarriorSkillShopList(4, shopList.data(), MAX_SHOPLIST));

    for (int line = 0; line < 3; ++line) {
        for (int col = 0; col < 8; ++col) {
            const int slot = line * 9 + col;
            const int expectedItem = wydm::kWarriorSkillItemStart + line * 8 + col;
            EXPECT_EQ(shopList[static_cast<size_t>(slot)].sIndex, expectedItem);
            EXPECT_EQ(
                wydm::ResolveLearnSkillIndex(4, shopList[static_cast<size_t>(slot)].sIndex),
                wydm::kWarriorBaseSkillStart + line * 8 + col);
        }
        EXPECT_EQ(shopList[static_cast<size_t>(line * 9 + 8)].sIndex, 0);
    }
}

TEST_CASE(ClassMasterFallbackPreventsLv0HpMpInflation) {
    auto computeLv0MaxHp = [](int cls, int classMaster, int level) -> int {
        constexpr int baseHp[5] = {80, 60, 70, 70, 95};
        const int effectiveLevel = (classMaster == ARCH || classMaster == MORTAL) ? level : (level + MAX_LEVEL);
        return baseHp[cls] + effectiveLevel * wydm::HpIncrementPerLevel(cls);
    };

    // 1. Zeroed/missing Ext2 trailer must clamp ClassMaster to MORTAL (2) so Lv0 HP is not inflated by +MAX_LEVEL.
    STRUCT_EXT2 legacyExt2{};
    STRUCT_MOBExtra extra{};
    extra.ClassMaster = 0;
    extra.Citizen = 0;
    extra.MortalFace = 0;
    EXPECT_FALSE(wydm::RestoreMobExtraFromExt2Trailer(legacyExt2, 45, extra));
    EXPECT_EQ(extra.ClassMaster, MORTAL);
    EXPECT_EQ(extra.MortalFace, 45);
    EXPECT_EQ(computeLv0MaxHp(4, extra.ClassMaster, 0), 95);
    EXPECT_EQ(computeLv0MaxHp(0, extra.ClassMaster, 0), 80);

    // 2. Valid WYDE trailer with ARCH (1) or CELESTIAL (3) must be preserved.
    STRUCT_EXT2 archExt2{};
    archExt2.Dummy[118] = 'W';
    archExt2.Dummy[119] = 'Y';
    archExt2.Dummy[120] = 'D';
    archExt2.Dummy[121] = 'E';
    archExt2.Dummy[122] = static_cast<char>(ARCH);
    archExt2.Dummy[123] = 2;
    archExt2.Dummy[124] = 45;
    archExt2.Dummy[125] = 0;
    STRUCT_MOBExtra archExtra{};
    EXPECT_TRUE(wydm::RestoreMobExtraFromExt2Trailer(archExt2, 1, archExtra));
    EXPECT_EQ(archExtra.ClassMaster, ARCH);
    EXPECT_EQ(archExtra.Citizen, 2);
    EXPECT_EQ(archExtra.MortalFace, 45);
    EXPECT_EQ(computeLv0MaxHp(4, archExtra.ClassMaster, 0), 95);

    STRUCT_EXT2 celExt2 = archExt2;
    celExt2.Dummy[122] = static_cast<char>(CELESTIAL);
    STRUCT_MOBExtra celExtra{};
    EXPECT_TRUE(wydm::RestoreMobExtraFromExt2Trailer(celExt2, 45, celExtra));
    EXPECT_EQ(celExtra.ClassMaster, CELESTIAL);
    EXPECT_EQ(computeLv0MaxHp(4, celExtra.ClassMaster, 0), 95 + MAX_LEVEL * 4);

    // 3. Corrupt WYDE trailer with out-of-range ClassMaster=0 or 99 still clamps to MORTAL.
    STRUCT_EXT2 badExt2 = archExt2;
    badExt2.Dummy[122] = 0;
    STRUCT_MOBExtra badExtra{};
    EXPECT_TRUE(wydm::RestoreMobExtraFromExt2Trailer(badExt2, 45, badExtra));
    EXPECT_EQ(badExtra.ClassMaster, MORTAL);
    badExt2.Dummy[122] = 99;
    EXPECT_TRUE(wydm::RestoreMobExtraFromExt2Trailer(badExt2, 45, badExtra));
    EXPECT_EQ(badExtra.ClassMaster, MORTAL);
}
