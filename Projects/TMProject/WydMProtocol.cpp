#include "pch.h"

#include "WydMProtocol.h"

#include "CPSock.h"
#include "ObjectManager.h"
#include "TMGlobal.h"
#include "TimerManager.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace wydm
{

namespace
{

void CopyBoundedString(char* dst, size_t dstSize, const char* src)
{
	if (!dst || dstSize == 0)
		return;
	std::memset(dst, 0, dstSize);
	if (!src)
		return;
	size_t len = 0;
	while (len + 1 < dstSize && src[len] != '\0')
	{
		dst[len] = src[len];
		++len;
	}
	dst[len] = '\0';
}

} // namespace

ProtocolClient::ProtocolClient()
{
	Reset();
}

ProtocolClient& ProtocolClient::Instance()
{
	static ProtocolClient instance;
	return instance;
}

void ProtocolClient::Reset()
{
	m_skillPreset = SkillPresetState{};
	for (size_t i = 0; i < kHotbarSlotCount; ++i)
		m_skillPreset.slots[i] = kEmptySkillSlot;
	m_transcendence = TranscendenceCastState{};
	m_equipEnhance = EquipEnhanceV2State{};
	m_equipTransfer = EquipTransferState{};
	m_seasonProgress = SeasonProgressState{};
	m_seasonClaim = SeasonClaimState{};
	m_royalArena = RoyalArenaQueueState{};
	m_autoHunt = AutoHuntConfigState{};
	m_questProgress = QuestProgressState{};
	m_mailBox = MailBoxState{};
}

void ProtocolClient::FillHeader(MSG_STANDARD& header, uint16_t opcode, uint16_t size)
{
	std::memset(&header, 0, sizeof(header));
	header.Size = size;
	header.Type = opcode;
	header.ID = g_pObjectManager ? static_cast<uint16_t>(g_pObjectManager->m_dwCharID) : 0u;
	header.Tick = g_pTimerManager ? g_pTimerManager->GetServerTime() : 0u;
}

bool ProtocolClient::SendRawPacket(const void* data, size_t size)
{
	if (!data || size < sizeof(MSG_STANDARD) || size > 0xFFFFu)
		return false;
	if (!g_pSocketManager || g_pSocketManager->Sock == 0)
		return false;

	char buffer[256];
	if (size > sizeof(buffer))
		return false;
	std::memcpy(buffer, data, size);
	return g_pSocketManager->SendOneMessage(buffer, static_cast<int>(size)) != 0;
}

bool ProtocolClient::HandlePacket(uint16_t opcode, const char* buf, uint16_t size)
{
	if (!buf || size < sizeof(MSG_STANDARD))
		return false;

	switch (opcode)
	{
	case kOpSkillPresetSync:
	{
		if (size < sizeof(MSG_SkillPresetSync))
			return false;
		MSG_SkillPresetSync pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_skillPreset.action = pkt.Action;
		m_skillPreset.presetIndex = pkt.PresetIndex;
		std::memcpy(m_skillPreset.slots, pkt.Slots, sizeof(m_skillPreset.slots));
		CopyBoundedString(m_skillPreset.presetName, sizeof(m_skillPreset.presetName), pkt.PresetName);
		m_skillPreset.rxCount += 1u;
		return true;
	}
	case kOpTranscendenceCast:
	{
		if (size < sizeof(MSG_TranscendenceCast))
			return false;
		MSG_TranscendenceCast pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_transcendence.skillId = pkt.SkillId;
		m_transcendence.targetId = pkt.TargetId;
		m_transcendence.damageMultiplierPercent = pkt.DamageMultiplierPercent;
		m_transcendence.nextReadySec = pkt.NextReadySec;
		m_transcendence.rxCount += 1u;
		return true;
	}
	case kOpEquipEnhanceV2:
	{
		if (size < sizeof(MSG_EquipEnhanceV2))
			return false;
		MSG_EquipEnhanceV2 pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_equipEnhance.carrySlot = pkt.CarrySlot;
		m_equipEnhance.useProtection = pkt.UseProtection;
		m_equipEnhance.resultCode = pkt.ResultCode;
		m_equipEnhance.newLevel = pkt.NewLevel;
		m_equipEnhance.newPityCount = pkt.NewPityCount;
		CopyBoundedString(m_equipEnhance.idempotencyKey, sizeof(m_equipEnhance.idempotencyKey), pkt.IdempotencyKey);
		m_equipEnhance.rxCount += 1u;
		return true;
	}
	case kOpEquipTransfer:
	{
		if (size < sizeof(MSG_EquipTransfer))
			return false;
		MSG_EquipTransfer pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_equipTransfer.sourceCarrySlot = pkt.SourceCarrySlot;
		m_equipTransfer.targetCarrySlot = pkt.TargetCarrySlot;
		m_equipTransfer.materialCarrySlot = pkt.MaterialCarrySlot;
		m_equipTransfer.resultCode = pkt.ResultCode;
		CopyBoundedString(m_equipTransfer.idempotencyKey, sizeof(m_equipTransfer.idempotencyKey), pkt.IdempotencyKey);
		m_equipTransfer.rxCount += 1u;
		return true;
	}
	case kOpSeasonProgress:
	{
		if (size < sizeof(MSG_SeasonProgress))
			return false;
		MSG_SeasonProgress pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_seasonProgress.seasonId = pkt.SeasonId;
		m_seasonProgress.points = pkt.Points;
		m_seasonProgress.tier = pkt.Tier;
		m_seasonProgress.premiumUnlocked = pkt.PremiumUnlocked;
		m_seasonProgress.freeClaimedBitmap = pkt.FreeClaimedBitmap;
		m_seasonProgress.premiumClaimedBitmap = pkt.PremiumClaimedBitmap;
		m_seasonProgress.rxCount += 1u;
		return true;
	}
	case kOpSeasonClaim:
	{
		if (size < sizeof(MSG_SeasonClaim))
			return false;
		MSG_SeasonClaim pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_seasonClaim.seasonId = pkt.SeasonId;
		m_seasonClaim.tier = pkt.Tier;
		m_seasonClaim.premiumTrack = pkt.PremiumTrack;
		m_seasonClaim.resultCode = pkt.ResultCode;
		m_seasonClaim.rxCount += 1u;
		return true;
	}
	case kOpRoyalArenaQueue:
	{
		if (size < sizeof(MSG_RoyalArenaQueue))
			return false;
		MSG_RoyalArenaQueue pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_royalArena.action = pkt.Action;
		m_royalArena.state = pkt.State;
		m_royalArena.team = pkt.Team;
		m_royalArena.resultCode = pkt.ResultCode;
		m_royalArena.queueCount = pkt.QueueCount;
		m_royalArena.winnerTeam = pkt.WinnerTeam;
		m_royalArena.teamAScore = pkt.TeamAScore;
		m_royalArena.teamBScore = pkt.TeamBScore;
		m_royalArena.mvpPlayerId = pkt.MvpPlayerId;
		m_royalArena.matchId = pkt.MatchId;
		m_royalArena.rxCount += 1u;
		return true;
	}
	case kOpAutoHuntConfig:
	{
		if (size < sizeof(MSG_AutoHuntConfig))
			return false;
		MSG_AutoHuntConfig pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_autoHunt.enabled = pkt.Enabled;
		m_autoHunt.hpThresholdPct = pkt.HpThresholdPct;
		m_autoHunt.mpThresholdPct = pkt.MpThresholdPct;
		m_autoHunt.searchRadius = pkt.SearchRadius;
		m_autoHunt.attackIntervalMs = pkt.AttackIntervalMs;
		m_autoHunt.potionCooldownMs = pkt.PotionCooldownMs;
		m_autoHunt.autoUseSkill = pkt.AutoUseSkill;
		m_autoHunt.resultCode = pkt.ResultCode;
		m_autoHunt.rxCount += 1u;
		return true;
	}
	case kOpQuestProgress:
	{
		if (size < sizeof(MSG_QuestProgress))
			return false;
		MSG_QuestProgress pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_questProgress.action = pkt.Action;
		m_questProgress.status = pkt.Status;
		m_questProgress.questId = pkt.QuestId;
		m_questProgress.progress = pkt.Progress;
		m_questProgress.targetCount = pkt.TargetCount;
		m_questProgress.targetX = pkt.TargetX;
		m_questProgress.targetY = pkt.TargetY;
		m_questProgress.objectiveType = pkt.ObjectiveType;
		m_questProgress.warpAllowed = pkt.WarpAllowed;
		m_questProgress.completedCount = pkt.Param;
		m_questProgress.rewardExp = pkt.RewardExp;
		m_questProgress.rewardGold = pkt.RewardGold;
		CopyBoundedString(m_questProgress.titleUtf8, sizeof(m_questProgress.titleUtf8), pkt.TitleUtf8);
		m_questProgress.rxCount += 1u;
		return true;
	}
	case kOpMailAction:
	{
		if (size < sizeof(MSG_MailAction))
			return false;
		MSG_MailAction pkt{};
		std::memcpy(&pkt, buf, sizeof(pkt));
		m_mailBox.lastAction = pkt.Action;
		m_mailBox.lastStatus = pkt.Status;
		m_mailBox.lastMailId = pkt.MailId;
		m_mailBox.rxCount += 1u;

		if (pkt.Action == 0u) // ListSync
		{
			m_mailBox.unreadCount = pkt.UnreadCount;
			if (pkt.Total == 0u)
			{
				m_mailBox.count = 0u;
				return true;
			}
			if (pkt.Index == 0u)
			{
				m_mailBox.count = 0u;
			}
			if (pkt.MailId > 0u)
			{
				size_t targetIdx = m_mailBox.count;
				for (size_t i = 0; i < m_mailBox.count; ++i)
				{
					if (m_mailBox.mails[i].mailId == pkt.MailId)
					{
						targetIdx = i;
						break;
					}
				}
				if (targetIdx < kMaxCachedMails)
				{
					auto& entry = m_mailBox.mails[targetIdx];
					entry.mailId = pkt.MailId;
					entry.rewardExp = pkt.RewardExp;
					entry.rewardGold = pkt.RewardGold;
					entry.rewardItemId = pkt.RewardItemId;
					entry.rewardItemQty = pkt.RewardItemQty;
					entry.read = (pkt.Flags & 0x01u) != 0u;
					entry.claimed = (pkt.Flags & 0x02u) != 0u;
					entry.hasAttachment = (pkt.Flags & 0x04u) != 0u;
					CopyBoundedString(entry.titleUtf8, sizeof(entry.titleUtf8), pkt.TitleUtf8);
					CopyBoundedString(entry.bodyUtf8, sizeof(entry.bodyUtf8), pkt.BodyUtf8);
					if (targetIdx == m_mailBox.count)
						m_mailBox.count += 1u;
				}
			}
			return true;
		}
		if (pkt.Action == 1u) // MarkRead
		{
			if (pkt.Status == 0u)
			{
				m_mailBox.unreadCount = pkt.UnreadCount;
				for (size_t i = 0; i < m_mailBox.count; ++i)
				{
					if (m_mailBox.mails[i].mailId == pkt.MailId)
					{
						m_mailBox.mails[i].read = true;
						break;
					}
				}
			}
			return true;
		}
		if (pkt.Action == 2u) // ClaimAttachment
		{
			if (pkt.Status == 0u)
			{
				m_mailBox.unreadCount = pkt.UnreadCount;
			}
			if (pkt.Status == 0u || pkt.Status == 1u)
			{
				for (size_t i = 0; i < m_mailBox.count; ++i)
				{
					if (m_mailBox.mails[i].mailId == pkt.MailId)
					{
						m_mailBox.mails[i].read = true;
						m_mailBox.mails[i].claimed = true;
						break;
					}
				}
			}
			return true;
		}
		if (pkt.Action == 3u) // Delete
		{
			if (pkt.Status == 0u)
			{
				m_mailBox.unreadCount = pkt.UnreadCount;
				for (size_t i = 0; i < m_mailBox.count; ++i)
				{
					if (m_mailBox.mails[i].mailId == pkt.MailId)
					{
						for (size_t j = i + 1u; j < m_mailBox.count; ++j)
							m_mailBox.mails[j - 1u] = m_mailBox.mails[j];
						m_mailBox.count -= 1u;
						break;
					}
				}
			}
			return true;
		}
		return true;
	}
	default:
		return false;
	}
}

bool ProtocolClient::SendSkillPresetSync(uint8_t action,
                                         uint8_t presetIndex,
                                         const int16_t* slots,
                                         int slotCount,
                                         const char* presetName)
{
	if (action > 1u || presetIndex >= kMaxSkillPresets)
		return false;

	MSG_SkillPresetSync pkt{};
	FillHeader(pkt.Header, kOpSkillPresetSync, static_cast<uint16_t>(sizeof(pkt)));
	pkt.Action = action;
	pkt.PresetIndex = presetIndex;
	for (size_t i = 0; i < kHotbarSlotCount; ++i)
		pkt.Slots[i] = kEmptySkillSlot;

	if (slots != nullptr && slotCount > 0)
	{
		const size_t count = (std::min)(static_cast<size_t>(slotCount), kHotbarSlotCount);
		for (size_t i = 0; i < count; ++i)
			pkt.Slots[i] = slots[i];
	}
	CopyBoundedString(pkt.PresetName, sizeof(pkt.PresetName), presetName);
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendTranscendenceCast(int16_t skillId, int16_t targetId)
{
	if (skillId <= 0 || targetId <= 0)
		return false;

	MSG_TranscendenceCast pkt{};
	FillHeader(pkt.Header, kOpTranscendenceCast, static_cast<uint16_t>(sizeof(pkt)));
	pkt.SkillId = skillId;
	pkt.TargetId = targetId;
	pkt.DamageMultiplierPercent = 0;
	pkt.NextReadySec = 0u;
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendEquipEnhanceV2(uint8_t carrySlot, bool useProtection, const char* idempotencyKey)
{
	if (carrySlot >= static_cast<uint8_t>(MAX_VISIBLE_CARRY))
		return false;

	MSG_EquipEnhanceV2 pkt{};
	FillHeader(pkt.Header, kOpEquipEnhanceV2, static_cast<uint16_t>(sizeof(pkt)));
	pkt.CarrySlot = carrySlot;
	pkt.UseProtection = useProtection ? 1u : 0u;
	pkt.ResultCode = 0u;
	pkt.NewLevel = 0u;
	pkt.NewPityCount = 0;
	CopyBoundedString(pkt.IdempotencyKey, sizeof(pkt.IdempotencyKey), idempotencyKey);
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendEquipTransfer(uint8_t sourceCarrySlot,
                                       uint8_t targetCarrySlot,
                                       uint8_t materialCarrySlot,
                                       const char* idempotencyKey)
{
	if (sourceCarrySlot >= static_cast<uint8_t>(MAX_VISIBLE_CARRY) ||
	    targetCarrySlot >= static_cast<uint8_t>(MAX_VISIBLE_CARRY) ||
	    materialCarrySlot >= static_cast<uint8_t>(MAX_VISIBLE_CARRY))
		return false;

	MSG_EquipTransfer pkt{};
	FillHeader(pkt.Header, kOpEquipTransfer, static_cast<uint16_t>(sizeof(pkt)));
	pkt.SourceCarrySlot = sourceCarrySlot;
	pkt.TargetCarrySlot = targetCarrySlot;
	pkt.MaterialCarrySlot = materialCarrySlot;
	pkt.ResultCode = 0u;
	CopyBoundedString(pkt.IdempotencyKey, sizeof(pkt.IdempotencyKey), idempotencyKey);
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendSeasonProgressReq()
{
	MSG_SeasonProgress pkt{};
	FillHeader(pkt.Header, kOpSeasonProgress, static_cast<uint16_t>(sizeof(pkt)));
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendSeasonClaim(uint32_t seasonId, uint16_t tier, bool premiumTrack)
{
	MSG_SeasonClaim pkt{};
	FillHeader(pkt.Header, kOpSeasonClaim, static_cast<uint16_t>(sizeof(pkt)));
	pkt.SeasonId = seasonId;
	pkt.Tier = tier;
	pkt.PremiumTrack = premiumTrack ? 1u : 0u;
	pkt.ResultCode = 0u;
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendRoyalArenaQueue(uint8_t action)
{
	if (action > 2u)
		return false;

	MSG_RoyalArenaQueue pkt{};
	FillHeader(pkt.Header, kOpRoyalArenaQueue, static_cast<uint16_t>(sizeof(pkt)));
	pkt.Action = action;
	pkt.Team = 255u;
	pkt.WinnerTeam = -1;
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendAutoHuntConfig(bool enabled,
                                        uint8_t hpThresholdPct,
                                        uint8_t mpThresholdPct,
                                        uint8_t searchRadius,
                                        uint16_t attackIntervalMs,
                                        uint16_t potionCooldownMs,
                                        uint8_t autoUseSkill)
{
	MSG_AutoHuntConfig pkt{};
	FillHeader(pkt.Header, kOpAutoHuntConfig, static_cast<uint16_t>(sizeof(pkt)));
	pkt.Enabled = enabled ? 1u : 0u;
	pkt.HpThresholdPct = hpThresholdPct;
	pkt.MpThresholdPct = mpThresholdPct;
	pkt.SearchRadius = searchRadius;
	pkt.AttackIntervalMs = attackIntervalMs;
	pkt.PotionCooldownMs = potionCooldownMs;
	pkt.AutoUseSkill = autoUseSkill != 0u ? 1u : 0u;
	pkt.ResultCode = 0u;
	pkt.Reserved = 0u;
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendQuestAction(uint8_t action, uint16_t questId, uint16_t param)
{
	if (action > 4u)
		return false;
	MSG_QuestProgress pkt{};
	FillHeader(pkt.Header, kOpQuestProgress, static_cast<uint16_t>(sizeof(pkt)));
	pkt.Action = action;
	pkt.QuestId = questId;
	pkt.Param = param;
	return SendRawPacket(&pkt, sizeof(pkt));
}

bool ProtocolClient::SendMailAction(uint8_t action, uint32_t mailId)
{
	if (action > 3u)
		return false;
	MSG_MailAction pkt{};
	FillHeader(pkt.Header, kOpMailAction, static_cast<uint16_t>(sizeof(pkt)));
	pkt.Action = action;
	pkt.MailId = mailId;
	return SendRawPacket(&pkt, sizeof(pkt));
}

const char* ProtocolClient::FormatSeasonProgressJson(char* out, size_t outSize) const
{
	if (!out || outSize == 0)
		return "{}";

	std::snprintf(
		out,
		outSize,
		"{\"received\":%s,\"rxCount\":%u,\"seasonId\":%u,\"points\":%u,\"tier\":%u,"
		"\"premiumUnlocked\":%s,\"freeClaimedBitmap\":\"%" PRIu64 "\",\"premiumClaimedBitmap\":\"%" PRIu64 "\","
		"\"lastClaimSeasonId\":%u,\"lastClaimTier\":%u,\"lastClaimPremium\":%s,"
		"\"lastClaimResultCode\":%u,\"lastClaimRxCount\":%u}",
		m_seasonProgress.rxCount > 0u ? "true" : "false",
		static_cast<unsigned int>(m_seasonProgress.rxCount),
		static_cast<unsigned int>(m_seasonProgress.seasonId),
		static_cast<unsigned int>(m_seasonProgress.points),
		static_cast<unsigned int>(m_seasonProgress.tier),
		m_seasonProgress.premiumUnlocked != 0u ? "true" : "false",
		m_seasonProgress.freeClaimedBitmap,
		m_seasonProgress.premiumClaimedBitmap,
		static_cast<unsigned int>(m_seasonClaim.seasonId),
		static_cast<unsigned int>(m_seasonClaim.tier),
		m_seasonClaim.premiumTrack != 0u ? "true" : "false",
		static_cast<unsigned int>(m_seasonClaim.resultCode),
		static_cast<unsigned int>(m_seasonClaim.rxCount));
	return out;
}

const char* ProtocolClient::FormatRoyalArenaJson(char* out, size_t outSize) const
{
	if (!out || outSize == 0)
		return "{}";

	std::snprintf(
		out,
		outSize,
		"{\"received\":%s,\"rxCount\":%u,\"action\":%u,\"state\":%u,\"team\":%u,"
		"\"resultCode\":%u,\"queueCount\":%u,\"winnerTeam\":%d,\"teamAScore\":%d,"
		"\"teamBScore\":%d,\"mvpPlayerId\":%d,\"matchId\":%u}",
		m_royalArena.rxCount > 0u ? "true" : "false",
		static_cast<unsigned int>(m_royalArena.rxCount),
		static_cast<unsigned int>(m_royalArena.action),
		static_cast<unsigned int>(m_royalArena.state),
		static_cast<unsigned int>(m_royalArena.team),
		static_cast<unsigned int>(m_royalArena.resultCode),
		static_cast<unsigned int>(m_royalArena.queueCount),
		static_cast<int>(m_royalArena.winnerTeam),
		static_cast<int>(m_royalArena.teamAScore),
		static_cast<int>(m_royalArena.teamBScore),
		static_cast<int>(m_royalArena.mvpPlayerId),
		static_cast<unsigned int>(m_royalArena.matchId));
	return out;
}

const char* ProtocolClient::FormatAutoHuntJson(char* out, size_t outSize) const
{
	if (!out || outSize == 0)
		return "{}";

	std::snprintf(
		out,
		outSize,
		"{\"received\":%s,\"rxCount\":%u,\"enabled\":%s,\"hpThresholdPct\":%u,"
		"\"mpThresholdPct\":%u,\"searchRadius\":%u,\"attackIntervalMs\":%u,"
		"\"potionCooldownMs\":%u,\"autoUseSkill\":%u,\"resultCode\":%u}",
		m_autoHunt.rxCount > 0u ? "true" : "false",
		static_cast<unsigned int>(m_autoHunt.rxCount),
		m_autoHunt.enabled != 0u ? "true" : "false",
		static_cast<unsigned int>(m_autoHunt.hpThresholdPct),
		static_cast<unsigned int>(m_autoHunt.mpThresholdPct),
		static_cast<unsigned int>(m_autoHunt.searchRadius),
		static_cast<unsigned int>(m_autoHunt.attackIntervalMs),
		static_cast<unsigned int>(m_autoHunt.potionCooldownMs),
		static_cast<unsigned int>(m_autoHunt.autoUseSkill),
		static_cast<unsigned int>(m_autoHunt.resultCode));
	return out;
}

} // namespace wydm
