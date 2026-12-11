#include "ProcessClientMessage.h"
#include "../WydM/SessionRegistry.h"
#include "../WydM/SidecarClient.h"
#include "../WydM/SkillPresets.h"

void Exec_MSG_SetShortSkill(int conn, char* pMsg)
{
	MSG_SetShortSkill* m = (MSG_SetShortSkill*)pMsg;

	memcpy(pMob[conn].MOB.SkillBar, m->Skill1, 4);
	memcpy(pUser[conn].CharShortSkill, m->Skill2, 16);
}

void Exec_MSG_SkillPresetSync(int conn, char* pMsg)
{
	if (conn <= 0 || conn >= MAX_USER || pUser[conn].Mode != USER_PLAY)
		return;

	MSG_SkillPresetSync* m = reinterpret_cast<MSG_SkillPresetSync*>(pMsg);
	if (m->Size < static_cast<short>(sizeof(MSG_SkillPresetSync)))
		return;

	m->PresetName[sizeof(m->PresetName) - 1] = 0;

	auto& reg = wydm::PlayerSessionRegistry::Default();
	wydm::SkillPresetManager& mgr = reg.PresetsFor(conn);
	wydm::LearnedSkillSet learned = wydm::LearnedSkillSet::FromMobBitmasks(
		pMob[conn].MOB.LearnedSkill,
		pMob[conn].Extra.SecLearnedSkill,
		pMob[conn].MOB.Class);

	wydm::HotbarSlots slots{};
	for (size_t i = 0; i < wydm::kHotbarSlotCount; ++i)
		slots[i] = m->Slots[i];

	if (m->Action == 0)
	{
		if (mgr.SavePreset(m->PresetIndex, slots, learned, m->PresetName) != wydm::PresetError::None)
			return;
	}
	else if (m->Action == 1)
	{
		wydm::HotbarSlots active{};
		if (mgr.SwitchPreset(m->PresetIndex, learned, active) != wydm::PresetError::None)
			return;

		for (size_t i = 0; i < 4; ++i)
			pMob[conn].MOB.SkillBar[i] = wydm::EncodeLegacyHotbarByte(active[i]);
		for (size_t i = 0; i < 16; ++i)
			pUser[conn].CharShortSkill[i] = wydm::EncodeLegacyHotbarByte(active[i]);
	}
	else
	{
		return;
	}

	const int64_t charId = reg.CharacterIdFor(conn);
	if (charId > 0)
	{
		wydm::SidecarClient::DefaultClient().SyncSkillPresetAsync(
			charId,
			mgr.BuildSyncPayload(m->PresetIndex));
	}
}


/*Bom, pra voces praticarem programação deixarei um desafio :)*/
/*Logo abaixo terá uma tabela das id's da 9ª a 12ª skill que ficam no skillbar*/
/*O desafio de vocês é fazer um for concertando a skillbar, Boa sorte a Todos*/
/*By Swedka :D*/

/* // All new skill's Index //
105 106 107 108 TK
109 110 111 112
113 114 115 116

117 118 119 120 FM
121 122 123 124
125 126 127 128

129 130 131 132 BM
133 134 135 136
137 138 139 140

141 142 143 144 HT
145 146 147 148
149 150 151 152
*/