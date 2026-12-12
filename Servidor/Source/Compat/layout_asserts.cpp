#include <cstddef>

#include "CPSock.h"
#include "Basedef.h"

#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "OpenWyd server persistence and wire formats require a little-endian target"
#endif

static_assert(sizeof(HEADER) == 12, "wire packet header layout changed");
static_assert(sizeof(MSG_STANDARD) == 12, "standard packet header layout changed");
static_assert(sizeof(STRUCT_ITEM) == 8, "persisted item layout changed");
static_assert(sizeof(STRUCT_ITEMLIST) == 140, "server ItemList.bin record layout changed");
static_assert(sizeof(STRUCT_SPELL) == 84, "server SkillData record layout changed");
static_assert(sizeof(STRUCT_ACCOUNTINFO) == 216, "persisted account info layout changed");
static_assert(sizeof(STRUCT_MOB) == 1040, "persisted mob layout changed");
static_assert(sizeof(STRUCT_ACCOUNTFILE) == 8792, "persisted account file must remain 8,792 bytes");
static_assert(sizeof(MSG_AccountLogin) == 116, "login packet layout changed");
static_assert(sizeof(MSG_CharacterLogin) == 20, "character login packet layout changed");
static_assert(sizeof(MSG_CreateCharacter) == 48, "character creation packet layout changed");

// WYD M Phase 04/08 wire protocol extensions (0x4101..0x4106)
static_assert(sizeof(MSG_SkillPresetSync) == 72, "MSG_SkillPresetSync wire layout changed");
static_assert(sizeof(MSG_TranscendenceCast) == 24, "MSG_TranscendenceCast wire layout changed");
static_assert(sizeof(MSG_EquipEnhanceV2) == 60, "MSG_EquipEnhanceV2 wire layout changed");
static_assert(sizeof(MSG_EquipTransfer) == 56, "MSG_EquipTransfer wire layout changed");
static_assert(sizeof(MSG_SeasonProgress) == 40, "MSG_SeasonProgress wire layout changed");
static_assert(offsetof(MSG_SeasonProgress, FreeClaimedBitmap) == 24,
              "MSG_SeasonProgress::FreeClaimedBitmap wire offset changed");
static_assert(offsetof(MSG_SeasonProgress, PremiumClaimedBitmap) == 32,
              "MSG_SeasonProgress::PremiumClaimedBitmap wire offset changed");
static_assert(sizeof(MSG_SeasonClaim) == 20, "MSG_SeasonClaim wire layout changed");
static_assert(sizeof(MSG_RoyalArenaQueue) == 32, "MSG_RoyalArenaQueue wire layout changed");
static_assert(offsetof(MSG_RoyalArenaQueue, Action) == 12,
              "MSG_RoyalArenaQueue::Action wire offset changed");
static_assert(offsetof(MSG_RoyalArenaQueue, QueueCount) == 16,
              "MSG_RoyalArenaQueue::QueueCount wire offset changed");
static_assert(offsetof(MSG_RoyalArenaQueue, MvpPlayerId) == 24,
              "MSG_RoyalArenaQueue::MvpPlayerId wire offset changed");
static_assert(offsetof(MSG_RoyalArenaQueue, MatchId) == 28,
              "MSG_RoyalArenaQueue::MatchId wire offset changed");
static_assert(sizeof(MSG_AutoHuntConfig) == 24, "MSG_AutoHuntConfig wire layout changed");
static_assert(offsetof(MSG_AutoHuntConfig, Enabled) == 12,
              "MSG_AutoHuntConfig::Enabled wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, HpThresholdPct) == 13,
              "MSG_AutoHuntConfig::HpThresholdPct wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, MpThresholdPct) == 14,
              "MSG_AutoHuntConfig::MpThresholdPct wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, SearchRadius) == 15,
              "MSG_AutoHuntConfig::SearchRadius wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, AttackIntervalMs) == 16,
              "MSG_AutoHuntConfig::AttackIntervalMs wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, PotionCooldownMs) == 18,
              "MSG_AutoHuntConfig::PotionCooldownMs wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, AutoUseSkill) == 20,
              "MSG_AutoHuntConfig::AutoUseSkill wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, ResultCode) == 21,
              "MSG_AutoHuntConfig::ResultCode wire offset changed");
static_assert(offsetof(MSG_AutoHuntConfig, Reserved) == 22,
              "MSG_AutoHuntConfig::Reserved wire offset changed");
