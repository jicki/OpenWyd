#pragma once

#include "Basedef.h"

#include <cstddef>
#include <cstdint>

namespace wydm
{

constexpr uint16_t kOpSkillPresetSync   = 0x4101u;
constexpr uint16_t kOpTranscendenceCast = 0x4102u;
constexpr uint16_t kOpEquipEnhanceV2    = 0x4103u;
constexpr uint16_t kOpEquipTransfer     = 0x4104u;
constexpr uint16_t kOpSeasonProgress    = 0x4105u;
constexpr uint16_t kOpSeasonClaim       = 0x4106u;
constexpr uint16_t kOpRoyalArenaQueue   = 0x4107u;
constexpr uint16_t kOpAutoHuntConfig    = 0x4108u;
constexpr uint16_t kOpQuestProgress     = 0x4109u;
constexpr uint16_t kOpMailAction        = 0x410Au;

constexpr size_t   kMaxCachedMails       = 20u;

constexpr size_t   kMaxSkillPresets      = 3u;
constexpr size_t   kHotbarSlotCount      = 16u;
constexpr int16_t  kEmptySkillSlot       = -1;
constexpr size_t   kPresetNameBytes      = 24u;
constexpr size_t   kIdempotencyKeyBytes  = 40u;

static_assert(sizeof(MSG_STANDARD) == 12, "MSG_STANDARD wire header must remain 12 bytes");

struct MSG_SkillPresetSync
{
	MSG_STANDARD Header;
	uint8_t      Action;      // 0 = Save, 1 = Switch
	uint8_t      PresetIndex; // 0..2
	int16_t      Slots[kHotbarSlotCount];
	char         PresetName[kPresetNameBytes];
};
static_assert(sizeof(MSG_SkillPresetSync) == 72, "MSG_SkillPresetSync wire size mismatch");
static_assert(offsetof(MSG_SkillPresetSync, Action) == 12, "MSG_SkillPresetSync::Action offset mismatch");
static_assert(offsetof(MSG_SkillPresetSync, PresetIndex) == 13, "MSG_SkillPresetSync::PresetIndex offset mismatch");
static_assert(offsetof(MSG_SkillPresetSync, Slots) == 14, "MSG_SkillPresetSync::Slots offset mismatch");
static_assert(offsetof(MSG_SkillPresetSync, PresetName) == 46, "MSG_SkillPresetSync::PresetName offset mismatch");

struct MSG_TranscendenceCast
{
	MSG_STANDARD Header;
	int16_t      SkillId;
	int16_t      TargetId;
	int32_t      DamageMultiplierPercent;
	uint32_t     NextReadySec;
};
static_assert(sizeof(MSG_TranscendenceCast) == 24, "MSG_TranscendenceCast wire size mismatch");
static_assert(offsetof(MSG_TranscendenceCast, SkillId) == 12, "MSG_TranscendenceCast::SkillId offset mismatch");
static_assert(offsetof(MSG_TranscendenceCast, TargetId) == 14, "MSG_TranscendenceCast::TargetId offset mismatch");
static_assert(offsetof(MSG_TranscendenceCast, DamageMultiplierPercent) == 16, "MSG_TranscendenceCast::DamageMultiplierPercent offset mismatch");
static_assert(offsetof(MSG_TranscendenceCast, NextReadySec) == 20, "MSG_TranscendenceCast::NextReadySec offset mismatch");

struct MSG_EquipEnhanceV2
{
	MSG_STANDARD Header;
	uint8_t      CarrySlot;
	uint8_t      UseProtection;
	uint8_t      ResultCode;
	uint8_t      NewLevel;
	int32_t      NewPityCount;
	char         IdempotencyKey[kIdempotencyKeyBytes];
};
static_assert(sizeof(MSG_EquipEnhanceV2) == 60, "MSG_EquipEnhanceV2 wire size mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, CarrySlot) == 12, "MSG_EquipEnhanceV2::CarrySlot offset mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, UseProtection) == 13, "MSG_EquipEnhanceV2::UseProtection offset mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, ResultCode) == 14, "MSG_EquipEnhanceV2::ResultCode offset mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, NewLevel) == 15, "MSG_EquipEnhanceV2::NewLevel offset mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, NewPityCount) == 16, "MSG_EquipEnhanceV2::NewPityCount offset mismatch");
static_assert(offsetof(MSG_EquipEnhanceV2, IdempotencyKey) == 20, "MSG_EquipEnhanceV2::IdempotencyKey offset mismatch");

struct MSG_EquipTransfer
{
	MSG_STANDARD Header;
	uint8_t      SourceCarrySlot;
	uint8_t      TargetCarrySlot;
	uint8_t      MaterialCarrySlot;
	uint8_t      ResultCode;
	char         IdempotencyKey[kIdempotencyKeyBytes];
};
static_assert(sizeof(MSG_EquipTransfer) == 56, "MSG_EquipTransfer wire size mismatch");
static_assert(offsetof(MSG_EquipTransfer, SourceCarrySlot) == 12, "MSG_EquipTransfer::SourceCarrySlot offset mismatch");
static_assert(offsetof(MSG_EquipTransfer, TargetCarrySlot) == 13, "MSG_EquipTransfer::TargetCarrySlot offset mismatch");
static_assert(offsetof(MSG_EquipTransfer, MaterialCarrySlot) == 14, "MSG_EquipTransfer::MaterialCarrySlot offset mismatch");
static_assert(offsetof(MSG_EquipTransfer, ResultCode) == 15, "MSG_EquipTransfer::ResultCode offset mismatch");
static_assert(offsetof(MSG_EquipTransfer, IdempotencyKey) == 16, "MSG_EquipTransfer::IdempotencyKey offset mismatch");

struct MSG_SeasonProgress
{
	MSG_STANDARD Header;
	uint32_t     SeasonId;
	uint32_t     Points;
	uint16_t     Tier;
	uint8_t      PremiumUnlocked;
	uint8_t      Reserved;
	uint64_t     FreeClaimedBitmap;
	uint64_t     PremiumClaimedBitmap;
};
static_assert(sizeof(MSG_SeasonProgress) == 40, "MSG_SeasonProgress wire size mismatch");
static_assert(offsetof(MSG_SeasonProgress, SeasonId) == 12, "MSG_SeasonProgress::SeasonId offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, Points) == 16, "MSG_SeasonProgress::Points offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, Tier) == 20, "MSG_SeasonProgress::Tier offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, PremiumUnlocked) == 22, "MSG_SeasonProgress::PremiumUnlocked offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, Reserved) == 23, "MSG_SeasonProgress::Reserved offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, FreeClaimedBitmap) == 24, "MSG_SeasonProgress::FreeClaimedBitmap offset mismatch");
static_assert(offsetof(MSG_SeasonProgress, PremiumClaimedBitmap) == 32, "MSG_SeasonProgress::PremiumClaimedBitmap offset mismatch");

struct MSG_SeasonClaim
{
	MSG_STANDARD Header;
	uint32_t     SeasonId;
	uint16_t     Tier;
	uint8_t      PremiumTrack;
	uint8_t      ResultCode;
};
static_assert(sizeof(MSG_SeasonClaim) == 20, "MSG_SeasonClaim wire size mismatch");
static_assert(offsetof(MSG_SeasonClaim, SeasonId) == 12, "MSG_SeasonClaim::SeasonId offset mismatch");
static_assert(offsetof(MSG_SeasonClaim, Tier) == 16, "MSG_SeasonClaim::Tier offset mismatch");
static_assert(offsetof(MSG_SeasonClaim, PremiumTrack) == 18, "MSG_SeasonClaim::PremiumTrack offset mismatch");
static_assert(offsetof(MSG_SeasonClaim, ResultCode) == 19, "MSG_SeasonClaim::ResultCode offset mismatch");

struct MSG_RoyalArenaQueue
{
	MSG_STANDARD Header;
	uint8_t      Action;      // 0 = Join, 1 = Leave, 2 = Query, 3 = MatchStart, 4 = MatchResult
	uint8_t      State;       // 0 = Idle, 1 = Queued, 2 = Active, 3 = Settled
	uint8_t      Team;        // 0 = Team A, 1 = Team B, 255 = Unassigned
	uint8_t      ResultCode;  // 0 = OK, 1 = AlreadyQueued, 2 = NotQueued, 3 = MatchInProgress, 4 = InvalidAction
	uint16_t     QueueCount;
	int16_t      WinnerTeam;  // -1 = Draw / N/A, 0 = Team A, 1 = Team B
	int16_t      TeamAScore;
	int16_t      TeamBScore;
	int32_t      MvpPlayerId;
	uint32_t     MatchId;
};
static_assert(sizeof(MSG_RoyalArenaQueue) == 32, "MSG_RoyalArenaQueue wire size mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, Action) == 12, "MSG_RoyalArenaQueue::Action offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, State) == 13, "MSG_RoyalArenaQueue::State offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, Team) == 14, "MSG_RoyalArenaQueue::Team offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, ResultCode) == 15, "MSG_RoyalArenaQueue::ResultCode offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, QueueCount) == 16, "MSG_RoyalArenaQueue::QueueCount offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, WinnerTeam) == 18, "MSG_RoyalArenaQueue::WinnerTeam offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, TeamAScore) == 20, "MSG_RoyalArenaQueue::TeamAScore offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, TeamBScore) == 22, "MSG_RoyalArenaQueue::TeamBScore offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, MvpPlayerId) == 24, "MSG_RoyalArenaQueue::MvpPlayerId offset mismatch");
static_assert(offsetof(MSG_RoyalArenaQueue, MatchId) == 28, "MSG_RoyalArenaQueue::MatchId offset mismatch");

struct MSG_AutoHuntConfig
{
	MSG_STANDARD Header;
	uint8_t      Enabled;          // 0 = Off, 1 = On
	uint8_t      HpThresholdPct;   // 0..95
	uint8_t      MpThresholdPct;   // 0..95
	uint8_t      SearchRadius;     // 1..12
	uint16_t     AttackIntervalMs; // >= 600
	uint16_t     PotionCooldownMs; // >= 1000
	uint8_t      AutoUseSkill;     // 0..1
	uint8_t      ResultCode;       // 0 = OK, 1 = Clamped, 2 = Rejected
	uint16_t     Reserved;         // 0
};
static_assert(sizeof(MSG_AutoHuntConfig) == 24, "MSG_AutoHuntConfig wire size mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, Enabled) == 12, "MSG_AutoHuntConfig::Enabled offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, HpThresholdPct) == 13, "MSG_AutoHuntConfig::HpThresholdPct offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, MpThresholdPct) == 14, "MSG_AutoHuntConfig::MpThresholdPct offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, SearchRadius) == 15, "MSG_AutoHuntConfig::SearchRadius offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, AttackIntervalMs) == 16, "MSG_AutoHuntConfig::AttackIntervalMs offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, PotionCooldownMs) == 18, "MSG_AutoHuntConfig::PotionCooldownMs offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, AutoUseSkill) == 20, "MSG_AutoHuntConfig::AutoUseSkill offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, ResultCode) == 21, "MSG_AutoHuntConfig::ResultCode offset mismatch");
static_assert(offsetof(MSG_AutoHuntConfig, Reserved) == 22, "MSG_AutoHuntConfig::Reserved offset mismatch");

struct MSG_QuestProgress
{
	MSG_STANDARD Header;
	uint8_t      Action;
	uint8_t      Status;
	uint16_t     QuestId;
	uint16_t     Progress;
	uint16_t     TargetCount;
	uint16_t     TargetX;
	uint16_t     TargetY;
	uint8_t      ObjectiveType;
	uint8_t      WarpAllowed;
	uint16_t     Param;
	uint32_t     RewardExp;
	uint32_t     RewardGold;
	char         TitleUtf8[64];
};
static_assert(sizeof(MSG_QuestProgress) == 100, "MSG_QuestProgress wire size mismatch");
static_assert(offsetof(MSG_QuestProgress, Action) == 12, "MSG_QuestProgress::Action offset mismatch");
static_assert(offsetof(MSG_QuestProgress, Status) == 13, "MSG_QuestProgress::Status offset mismatch");
static_assert(offsetof(MSG_QuestProgress, QuestId) == 14, "MSG_QuestProgress::QuestId offset mismatch");
static_assert(offsetof(MSG_QuestProgress, Progress) == 16, "MSG_QuestProgress::Progress offset mismatch");
static_assert(offsetof(MSG_QuestProgress, TargetCount) == 18, "MSG_QuestProgress::TargetCount offset mismatch");
static_assert(offsetof(MSG_QuestProgress, TargetX) == 20, "MSG_QuestProgress::TargetX offset mismatch");
static_assert(offsetof(MSG_QuestProgress, TargetY) == 22, "MSG_QuestProgress::TargetY offset mismatch");
static_assert(offsetof(MSG_QuestProgress, ObjectiveType) == 24, "MSG_QuestProgress::ObjectiveType offset mismatch");
static_assert(offsetof(MSG_QuestProgress, WarpAllowed) == 25, "MSG_QuestProgress::WarpAllowed offset mismatch");
static_assert(offsetof(MSG_QuestProgress, Param) == 26, "MSG_QuestProgress::Param offset mismatch");
static_assert(offsetof(MSG_QuestProgress, RewardExp) == 28, "MSG_QuestProgress::RewardExp offset mismatch");
static_assert(offsetof(MSG_QuestProgress, RewardGold) == 32, "MSG_QuestProgress::RewardGold offset mismatch");
static_assert(offsetof(MSG_QuestProgress, TitleUtf8) == 36, "MSG_QuestProgress::TitleUtf8 offset mismatch");

struct MSG_MailAction
{
	MSG_STANDARD Header;
	uint8_t      Action;        // 0 = ListSync, 1 = MarkRead, 2 = ClaimAttachment, 3 = Delete
	uint8_t      Status;        // 0 = OK, 1 = AlreadyClaimed, 2 = NotFound, 3 = Error, 4 = InventoryFull
	uint16_t     UnreadCount;
	uint32_t     MailId;
	uint32_t     RewardExp;
	uint32_t     RewardGold;
	uint16_t     RewardItemId;
	uint16_t     RewardItemQty;
	uint8_t      Flags;         // bit0 = read, bit1 = claimed, bit2 = hasAttachment
	uint8_t      Index;
	uint8_t      Total;
	uint8_t      Reserved;
	char         TitleUtf8[48];
	char         BodyUtf8[96];
};
static_assert(sizeof(MSG_MailAction) == 180, "MSG_MailAction wire size mismatch");
static_assert(offsetof(MSG_MailAction, Action) == 12, "MSG_MailAction::Action offset mismatch");
static_assert(offsetof(MSG_MailAction, Status) == 13, "MSG_MailAction::Status offset mismatch");
static_assert(offsetof(MSG_MailAction, UnreadCount) == 14, "MSG_MailAction::UnreadCount offset mismatch");
static_assert(offsetof(MSG_MailAction, MailId) == 16, "MSG_MailAction::MailId offset mismatch");
static_assert(offsetof(MSG_MailAction, RewardExp) == 20, "MSG_MailAction::RewardExp offset mismatch");
static_assert(offsetof(MSG_MailAction, RewardGold) == 24, "MSG_MailAction::RewardGold offset mismatch");
static_assert(offsetof(MSG_MailAction, RewardItemId) == 28, "MSG_MailAction::RewardItemId offset mismatch");
static_assert(offsetof(MSG_MailAction, RewardItemQty) == 30, "MSG_MailAction::RewardItemQty offset mismatch");
static_assert(offsetof(MSG_MailAction, Flags) == 32, "MSG_MailAction::Flags offset mismatch");
static_assert(offsetof(MSG_MailAction, Index) == 33, "MSG_MailAction::Index offset mismatch");
static_assert(offsetof(MSG_MailAction, Total) == 34, "MSG_MailAction::Total offset mismatch");
static_assert(offsetof(MSG_MailAction, Reserved) == 35, "MSG_MailAction::Reserved offset mismatch");
static_assert(offsetof(MSG_MailAction, TitleUtf8) == 36, "MSG_MailAction::TitleUtf8 offset mismatch");
static_assert(offsetof(MSG_MailAction, BodyUtf8) == 84, "MSG_MailAction::BodyUtf8 offset mismatch");

struct SkillPresetState
{
	uint8_t  action = 0;
	uint8_t  presetIndex = 0;
	int16_t  slots[kHotbarSlotCount]{};
	char     presetName[kPresetNameBytes]{};
	uint32_t rxCount = 0;
};

struct TranscendenceCastState
{
	int16_t  skillId = 0;
	int16_t  targetId = 0;
	int32_t  damageMultiplierPercent = 0;
	uint32_t nextReadySec = 0;
	uint32_t rxCount = 0;
};

struct EquipEnhanceV2State
{
	uint8_t  carrySlot = 0;
	uint8_t  useProtection = 0;
	uint8_t  resultCode = 0;
	uint8_t  newLevel = 0;
	int32_t  newPityCount = 0;
	char     idempotencyKey[kIdempotencyKeyBytes]{};
	uint32_t rxCount = 0;
};

struct EquipTransferState
{
	uint8_t  sourceCarrySlot = 0;
	uint8_t  targetCarrySlot = 0;
	uint8_t  materialCarrySlot = 0;
	uint8_t  resultCode = 0;
	char     idempotencyKey[kIdempotencyKeyBytes]{};
	uint32_t rxCount = 0;
};

struct SeasonProgressState
{
	uint32_t seasonId = 0;
	uint32_t points = 0;
	uint16_t tier = 0;
	uint8_t  premiumUnlocked = 0;
	uint64_t freeClaimedBitmap = 0;
	uint64_t premiumClaimedBitmap = 0;
	uint32_t rxCount = 0;
};

struct SeasonClaimState
{
	uint32_t seasonId = 0;
	uint16_t tier = 0;
	uint8_t  premiumTrack = 0;
	uint8_t  resultCode = 0;
	uint32_t rxCount = 0;
};

struct RoyalArenaQueueState
{
	uint8_t  action = 0;
	uint8_t  state = 0;
	uint8_t  team = 255;
	uint8_t  resultCode = 0;
	uint16_t queueCount = 0;
	int16_t  winnerTeam = -1;
	int16_t  teamAScore = 0;
	int16_t  teamBScore = 0;
	int32_t  mvpPlayerId = 0;
	uint32_t matchId = 0;
	uint32_t rxCount = 0;
};

struct AutoHuntConfigState
{
	uint8_t  enabled = 0;
	uint8_t  hpThresholdPct = 60;
	uint8_t  mpThresholdPct = 35;
	uint8_t  searchRadius = 8;
	uint16_t attackIntervalMs = 800;
	uint16_t potionCooldownMs = 2000;
	uint8_t  autoUseSkill = 0;
	uint8_t  resultCode = 0;
	uint32_t rxCount = 0;
};

struct QuestProgressState
{
	uint8_t  action = 0;
	uint8_t  status = 0;
	uint16_t questId = 0;
	uint16_t progress = 0;
	uint16_t targetCount = 0;
	uint16_t targetX = 0;
	uint16_t targetY = 0;
	uint8_t  objectiveType = 0;
	uint8_t  warpAllowed = 0;
	uint16_t completedCount = 0;
	uint32_t rewardExp = 0;
	uint32_t rewardGold = 0;
	char     titleUtf8[64]{};
	uint32_t rxCount = 0;
};

struct MailEntryState
{
	uint32_t mailId = 0;
	uint32_t rewardExp = 0;
	uint32_t rewardGold = 0;
	uint16_t rewardItemId = 0;
	uint16_t rewardItemQty = 0;
	bool     read = false;
	bool     claimed = false;
	bool     hasAttachment = false;
	char     titleUtf8[48]{};
	char     bodyUtf8[96]{};
};

struct MailBoxState
{
	uint16_t       unreadCount = 0;
	uint8_t        lastStatus = 0;
	uint8_t        lastAction = 0;
	uint32_t       lastMailId = 0;
	uint32_t       rxCount = 0;
	size_t         count = 0;
	MailEntryState mails[kMaxCachedMails]{};
};

class ProtocolClient
{
public:
	static ProtocolClient& Instance();

	void Reset();

	bool HandlePacket(uint16_t opcode, const char* buf, uint16_t size);

	bool SendSkillPresetSync(uint8_t action,
	                         uint8_t presetIndex,
	                         const int16_t* slots,
	                         int slotCount,
	                         const char* presetName);
	bool SendTranscendenceCast(int16_t skillId, int16_t targetId);
	bool SendEquipEnhanceV2(uint8_t carrySlot, bool useProtection, const char* idempotencyKey);
	bool SendEquipTransfer(uint8_t sourceCarrySlot,
	                       uint8_t targetCarrySlot,
	                       uint8_t materialCarrySlot,
	                       const char* idempotencyKey);
	bool SendSeasonProgressReq();
	bool SendSeasonClaim(uint32_t seasonId, uint16_t tier, bool premiumTrack);
	bool SendRoyalArenaQueue(uint8_t action);
	bool SendAutoHuntConfig(bool enabled,
	                        uint8_t hpThresholdPct,
	                        uint8_t mpThresholdPct,
	                        uint8_t searchRadius,
	                        uint16_t attackIntervalMs,
	                        uint16_t potionCooldownMs,
	                        uint8_t autoUseSkill);
	bool SendQuestAction(uint8_t action, uint16_t questId, uint16_t param = 0u);
	bool SendMailAction(uint8_t action, uint32_t mailId = 0u);

	const SkillPresetState& LastSkillPreset() const { return m_skillPreset; }
	const TranscendenceCastState& LastTranscendenceCast() const { return m_transcendence; }
	const EquipEnhanceV2State& LastEquipEnhance() const { return m_equipEnhance; }
	const EquipTransferState& LastEquipTransfer() const { return m_equipTransfer; }
	const SeasonProgressState& SeasonProgress() const { return m_seasonProgress; }
	const SeasonClaimState& LastSeasonClaim() const { return m_seasonClaim; }
	const RoyalArenaQueueState& LastRoyalArenaQueue() const { return m_royalArena; }
	const AutoHuntConfigState& LastAutoHuntConfig() const { return m_autoHunt; }
	const QuestProgressState& LastQuestProgress() const { return m_questProgress; }
	const MailBoxState& MailBox() const { return m_mailBox; }

	const char* FormatSeasonProgressJson(char* out, size_t outSize) const;
	const char* FormatRoyalArenaJson(char* out, size_t outSize) const;
	const char* FormatAutoHuntJson(char* out, size_t outSize) const;

private:
	ProtocolClient();

	static void FillHeader(MSG_STANDARD& header, uint16_t opcode, uint16_t size);
	static bool SendRawPacket(const void* data, size_t size);

	SkillPresetState       m_skillPreset{};
	TranscendenceCastState m_transcendence{};
	EquipEnhanceV2State    m_equipEnhance{};
	EquipTransferState     m_equipTransfer{};
	SeasonProgressState    m_seasonProgress{};
	SeasonClaimState       m_seasonClaim{};
	RoyalArenaQueueState   m_royalArena{};
	AutoHuntConfigState    m_autoHunt{};
	QuestProgressState     m_questProgress{};
	MailBoxState           m_mailBox{};
};

} // namespace wydm
